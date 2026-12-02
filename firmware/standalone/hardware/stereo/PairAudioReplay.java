import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattDescriptor;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothProfile;
import android.content.Context;
import android.os.Handler;
import android.os.HandlerThread;
import android.os.SystemClock;
import android.util.Base64;

import java.util.UUID;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** Observe the bounded synthetic microphone stream on the physical right link. */
final class PairAudioReplay extends BluetoothGattCallback {
    private static final UUID CONTROL_SERVICE = uuid("5450");
    private static final UUID WRITE = uuid("5401");
    private static final UUID CONTROL_NOTIFY = uuid("5402");
    private static final UUID RENDER_SERVICE = uuid("6450");
    private static final UUID RENDER_NOTIFY = uuid("6402");
    private static final UUID CCCD = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");
    private static final int GROUPS = 20;

    private final boolean fastLink;
    private final CountDownLatch done = new CountDownLatch(1);
    private BluetoothGattCharacteristic write;
    private BluetoothGattCharacteristic render;
    private volatile int groups;
    private volatile boolean stopped;

    private static UUID uuid(String suffix) {
        return UUID.fromString("00002760-08c2-11e1-9073-0e8ac72e" + suffix);
    }

    private PairAudioReplay(boolean fastLink) {
        this.fastLink = fastLink;
    }

    static boolean check(Context context, BluetoothDevice target, boolean fastLink) throws InterruptedException {
        HandlerThread callbacks = new HandlerThread("audio-replay-gatt");
        callbacks.start();
        PairAudioReplay probe = new PairAudioReplay(fastLink);
        BluetoothGatt link = null;
        try {
            link = target.connectGatt(context, false, probe, BluetoothDevice.TRANSPORT_LE,
                                      BluetoothDevice.PHY_LE_1M_MASK, new Handler(callbacks.getLooper()));
            return link != null && probe.done.await(25, TimeUnit.SECONDS)
                   && probe.groups == GROUPS && probe.stopped;
        } finally {
            if (link != null) {
                link.disconnect();
                link.close();
            }
            callbacks.quitSafely();
        }
    }

    @Override public void onConnectionStateChange(BluetoothGatt link, int status, int state) {
        if (status == BluetoothGatt.GATT_SUCCESS && state == BluetoothProfile.STATE_CONNECTED) {
            if (fastLink && !link.requestConnectionPriority(BluetoothGatt.CONNECTION_PRIORITY_HIGH)) {
                done.countDown();
                return;
            }
            if (link.requestMtu(220)) return;
        }
        done.countDown();
    }

    @Override public void onMtuChanged(BluetoothGatt link, int mtu, int status) {
        if (status != BluetoothGatt.GATT_SUCCESS || mtu < 208 || !link.discoverServices()) done.countDown();
    }

    @Override public void onServicesDiscovered(BluetoothGatt link, int status) {
        BluetoothGattService control = link.getService(CONTROL_SERVICE);
        BluetoothGattService audio = link.getService(RENDER_SERVICE);
        if (status != BluetoothGatt.GATT_SUCCESS || control == null || audio == null) {
            done.countDown();
            return;
        }
        if (fastLink) link.setPreferredPhy(BluetoothDevice.PHY_LE_2M_MASK, BluetoothDevice.PHY_LE_2M_MASK,
                                          BluetoothDevice.PHY_OPTION_NO_PREFERRED);
        write = control.getCharacteristic(WRITE);
        render = audio.getCharacteristic(RENDER_NOTIFY);
        if (write == null || render == null || !subscribe(link, control.getCharacteristic(CONTROL_NOTIFY))) {
            done.countDown();
        }
    }

    private static boolean subscribe(BluetoothGatt link, BluetoothGattCharacteristic characteristic) {
        if (characteristic == null || !link.setCharacteristicNotification(characteristic, true)) return false;
        BluetoothGattDescriptor descriptor = characteristic.getDescriptor(CCCD);
        return descriptor != null && link.writeDescriptor(descriptor, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE) == 0;
    }

    @Override public void onPhyUpdate(BluetoothGatt link, int tx, int rx, int status) {
        if (fastLink) System.out.println("audio_phy_tx=" + tx + " rx=" + rx + " status=" + status);
    }

    @Override public void onDescriptorWrite(BluetoothGatt link, BluetoothGattDescriptor descriptor, int status) {
        if (status != BluetoothGatt.GATT_SUCCESS) {
            done.countDown();
        } else if (RENDER_NOTIFY.equals(descriptor.getCharacteristic().getUuid())) {
            if (!control(link, true)) done.countDown();
        } else if (!subscribe(link, render)) {
            done.countDown();
        }
    }

    @Override public void onCharacteristicChanged(BluetoothGatt link, BluetoothGattCharacteristic characteristic, byte[] bytes) {
        if (RENDER_NOTIFY.equals(characteristic.getUuid())) {
            // The final receive callback queues stop; a streamed group can already be in flight.
            if (groups == GROUPS) return;
            if (bytes.length != 205 || (bytes[204] & 0xff) != groups) {
                done.countDown();
                return;
            }
            System.out.println("audio_arrival_ns=" + SystemClock.elapsedRealtimeNanos());
            System.out.println("audio_group=" + Base64.encodeToString(bytes, Base64.NO_WRAP));
            if (++groups == GROUPS && !control(link, false)) done.countDown();
        } else if (groups == GROUPS && bytes.length >= 8 && (bytes[2] & 0xff) == 0x66
                && (bytes[6] & 0xff) == 0xe0) {
            stopped = true;
            done.countDown();
        }
    }

    private boolean control(BluetoothGatt link, boolean enabled) {
        byte[] frame = {(byte)0xaa, 0x21, (byte)(enabled ? 0x65 : 0x66), 11, 1, 1, (byte)0xe0, 0x20,
                        8, 15, 16, 1, (byte)0x92, 1, 2, 8, (byte)(enabled ? 1 : 0), 0, 0};
        int crc = 0xffff;
        for (int i = 8; i < frame.length - 2; i++) {
            crc ^= (frame[i] & 0xff) << 8;
            for (int bit = 0; bit < 8; bit++) {
                crc = ((crc << 1) ^ ((crc & 0x8000) != 0 ? 0x1021 : 0)) & 0xffff;
            }
        }
        frame[17] = (byte)crc;
        frame[18] = (byte)(crc >> 8);
        return link.writeCharacteristic(write, frame, BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE) == 0;
    }
}
