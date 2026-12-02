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

import java.util.UUID;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

/** Start the normal Faceclaw authentication exchange on only the selected temple. */
final class PairGatt extends BluetoothGattCallback {
    private static final UUID SERVICE = UUID.fromString("00002760-08c2-11e1-9073-0e8ac72e5450");
    private static final UUID WRITE = UUID.fromString("00002760-08c2-11e1-9073-0e8ac72e5401");
    private static final UUID NOTIFY = UUID.fromString("00002760-08c2-11e1-9073-0e8ac72e5402");
    private static final UUID CCCD = UUID.fromString("00002902-0000-1000-8000-00805f9b34fb");

    private BluetoothGattCharacteristic write;

    static BluetoothGatt connect(Context context, BluetoothDevice target) {
        return target.connectGatt(context, false, new PairGatt(), BluetoothDevice.TRANSPORT_LE);
    }

    static int checkAudioMtu(Context context, BluetoothDevice target) throws InterruptedException {
        CountDownLatch report = new CountDownLatch(1);
        AtomicInteger mtu = new AtomicInteger();
        BluetoothGattCallback callback = new BluetoothGattCallback() {
            @Override public void onConnectionStateChange(BluetoothGatt link, int status, int state) {
                if (status != BluetoothGatt.GATT_SUCCESS || state == BluetoothProfile.STATE_DISCONNECTED
                        || (state == BluetoothProfile.STATE_CONNECTED && !link.requestMtu(220))) {
                    report.countDown();
                }
            }

            @Override public void onMtuChanged(BluetoothGatt link, int size, int status) {
                if (status == BluetoothGatt.GATT_SUCCESS) mtu.set(size);
                report.countDown();
            }
        };
        HandlerThread callbacks = new HandlerThread("audio-mtu-gatt");
        callbacks.start();
        BluetoothGatt link = null;
        try {
            link = target.connectGatt(context, false, callback, BluetoothDevice.TRANSPORT_LE,
                                      BluetoothDevice.PHY_LE_1M_MASK, new Handler(callbacks.getLooper()));
            if (link == null || !report.await(20, TimeUnit.SECONDS)) return 0;
            return mtu.get();
        } finally {
            if (link != null) {
                link.disconnect();
                link.close();
            }
            callbacks.quitSafely();
        }
    }

    @Override public void onConnectionStateChange(BluetoothGatt link, int status, int state) {
        System.out.println("gatt status=" + status + " state=" + state);
        if (status == BluetoothGatt.GATT_SUCCESS && state == BluetoothProfile.STATE_CONNECTED) {
            link.discoverServices();
        }
    }

    @Override public void onServicesDiscovered(BluetoothGatt link, int status) {
        System.out.println("gatt discovery=" + status);
        BluetoothGattService service = link.getService(SERVICE);
        if (status != BluetoothGatt.GATT_SUCCESS || service == null) return;
        write = service.getCharacteristic(WRITE);
        BluetoothGattCharacteristic notify = service.getCharacteristic(NOTIFY);
        if (write == null || notify == null || !link.setCharacteristicNotification(notify, true)) return;
        BluetoothGattDescriptor descriptor = notify.getDescriptor(CCCD);
        if (descriptor != null) link.writeDescriptor(descriptor, BluetoothGattDescriptor.ENABLE_NOTIFICATION_VALUE);
    }

    @Override public void onDescriptorWrite(BluetoothGatt link, BluetoothGattDescriptor descriptor, int status) {
        if (status == BluetoothGatt.GATT_SUCCESS && CCCD.equals(descriptor.getUuid())) {
            int result = link.writeCharacteristic(write, authentication(), BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE);
            System.out.println("gatt authentication=" + result);
        }
    }

    private static byte[] authentication() {
        byte[] frame = {(byte)0xaa, 0x21, 0x64, 12, 1, 1, (byte)0x80, 0,
                        8, 4, 0x10, 1, 0x1a, 4, 8, 1, 0x10, 4, 0, 0};
        int crc = 0xffff;
        for (int i = 8; i < 18; i++) {
            crc ^= (frame[i] & 0xff) << 8;
            for (int bit = 0; bit < 8; bit++) {
                crc = ((crc << 1) ^ ((crc & 0x8000) != 0 ? 0x1021 : 0)) & 0xffff;
            }
        }
        frame[18] = (byte)crc;
        frame[19] = (byte)(crc >> 8);
        return frame;
    }
}
