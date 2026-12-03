import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
import android.bluetooth.BluetoothGattCallback;
import android.bluetooth.BluetoothGattCharacteristic;
import android.bluetooth.BluetoothGattService;
import android.bluetooth.BluetoothManager;
import android.bluetooth.BluetoothProfile;
import android.content.Context;
import android.os.Build;
import android.os.Looper;
import android.os.Process;
import android.os.SystemClock;

import java.util.UUID;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;

/** Hold the standard mixed mic on an existing bonded Q25 GATT link for one minute. */
public final class HoldMono extends BluetoothGattCallback {
    private static final UUID CONTROL = uuid("5450");
    private static final UUID WRITE = uuid("5401");
    private static final UUID NOTIFY = uuid("5402");
    private static final int START = 0xd4;
    private static final int STOP = 0xd5;

    private final CountDownLatch ready = new CountDownLatch(1);
    private final CountDownLatch started = new CountDownLatch(1);
    private final CountDownLatch stopped = new CountDownLatch(1);
    private volatile BluetoothGattCharacteristic write;

    private static UUID uuid(String suffix) {
        return UUID.fromString("00002760-08c2-11e1-9073-0e8ac72e" + suffix);
    }

    public static void main(String[] args) throws Exception {
        if (!"Q25".equals(Build.DEVICE) || Process.myUid() != 2000 || args.length != 1
                || !args[0].matches("(?:[0-9A-F]{2}:){5}[0-9A-F]{2}")) {
            throw new IllegalArgumentException("Expected one manifest address on the Q25 ADB shell");
        }
        Looper.prepareMainLooper();
        Class<?> activityThread = Class.forName("android.app.ActivityThread");
        Object thread = activityThread.getMethod("systemMain").invoke(null);
        Context system = (Context) activityThread.getMethod("getSystemContext").invoke(thread);
        Context shell = system.createPackageContext("com.android.shell", 0);
        Class<?> initializer = Class.forName("android.bluetooth.BluetoothFrameworkInitializer");
        if (initializer.getMethod("getBluetoothServiceManager").invoke(null) == null) {
            Class<?> manager = Class.forName("android.os.BluetoothServiceManager");
            initializer.getMethod("setBluetoothServiceManager", manager)
                    .invoke(null, manager.getConstructor().newInstance());
        }
        BluetoothManager manager = shell.getSystemService(BluetoothManager.class);
        BluetoothAdapter adapter = manager.getAdapter();
        BluetoothDevice target = adapter.getRemoteLeDevice(args[0], BluetoothDevice.ADDRESS_TYPE_RANDOM);
        if (target.getBondState() != BluetoothDevice.BOND_BONDED
                || manager.getConnectionState(target, BluetoothProfile.GATT) != BluetoothProfile.STATE_CONNECTED) {
            throw new IllegalStateException("The bonded Faceclaw link must already be connected");
        }
        HoldMono probe = new HoldMono();
        BluetoothGatt link = target.connectGatt(shell, false, probe, BluetoothDevice.TRANSPORT_LE);
        if (link == null) throw new IllegalStateException("Could not attach to the GATT link");
        boolean enabled = false;
        try {
            if (!probe.ready.await(12, TimeUnit.SECONDS) || probe.write == null) {
                throw new IllegalStateException("GATT audio control unavailable");
            }
            enabled = probe.setMic(link, START, true);
            if (!enabled || !probe.started.await(5, TimeUnit.SECONDS)) {
                throw new IllegalStateException("Mixed mic enable acknowledgment missing");
            }
            System.out.println("mic_enable_ack=true");
            SystemClock.sleep(60_000);
        } finally {
            try {
                if (enabled && (!probe.setMic(link, STOP, false) || !probe.stopped.await(5, TimeUnit.SECONDS))) {
                    throw new IllegalStateException("Mixed mic disable acknowledgment missing");
                }
                if (enabled) System.out.println("mic_disable_ack=true");
            } finally {
                // Close this client without requesting a disconnect from the shared link.
                link.close();
            }
        }
    }

    @Override public void onConnectionStateChange(BluetoothGatt link, int status, int state) {
        if (status != BluetoothGatt.GATT_SUCCESS || state != BluetoothProfile.STATE_CONNECTED
                || !link.discoverServices()) {
            ready.countDown();
        }
    }

    @Override public void onServicesDiscovered(BluetoothGatt link, int status) {
        BluetoothGattService service = link.getService(CONTROL);
        if (status == BluetoothGatt.GATT_SUCCESS && service != null) {
            BluetoothGattCharacteristic notify = service.getCharacteristic(NOTIFY);
            // Faceclaw already owns the control CCCD on this physical connection.
            if (notify != null && link.setCharacteristicNotification(notify, true)) {
                write = service.getCharacteristic(WRITE);
            }
        }
        ready.countDown();
    }

    @Override public void onCharacteristicChanged(BluetoothGatt link, BluetoothGattCharacteristic channel,
                                                  byte[] bytes) {
        if (!NOTIFY.equals(channel.getUuid()) || bytes.length < 14
                || (bytes[0] & 0xff) != 0xaa || (bytes[1] & 0xff) != 0x12
                || (bytes[6] & 0xff) != 0xe0 || bytes[8] != 8 || bytes[10] != 16) return;
        int id = (bytes[11] & 0x7f) | 0x80;
        // Rev 45 echoes the protobuf request ID. Standalone also echoes the outer sequence.
        if (!(bytes[9] == 16 && (bytes[12] & 0xff) == 0x9a)
                && !(bytes[9] == 15 && (bytes[2] & 0xff) == id)) return;
        if (id == START) started.countDown();
        if (id == STOP) stopped.countDown();
    }

    private boolean setMic(BluetoothGatt link, int id, boolean enabled) {
        byte[] frame = {(byte)0xaa, 0x21, (byte)id, 11, 1, 1, (byte)0xe0, 0x20,
                        8, 15, 16, (byte)(id & 0x7f), (byte)0x92, 1, 2, 8, (byte)(enabled ? 1 : 0), 0, 0};
        int crc = 0xffff;
        for (int i = 8; i < frame.length - 2; i++) {
            crc ^= (frame[i] & 0xff) << 8;
            for (int bit = 0; bit < 8; bit++) {
                crc = ((crc << 1) ^ ((crc & 0x8000) == 0 ? 0 : 0x1021)) & 0xffff;
            }
        }
        frame[17] = (byte)crc;
        frame[18] = (byte)(crc >> 8);
        return link.writeCharacteristic(write, frame, BluetoothGattCharacteristic.WRITE_TYPE_NO_RESPONSE) == 0;
    }
}
