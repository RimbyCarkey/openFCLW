import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothManager;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;

public final class PairTrial {
    // Android Settings' consent-only variant. Passkey and PIN variants require a person.
    private static final int CONSENT = 3;
    private static final String PRIVILEGED = "android.permission.BLUETOOTH_PRIVILEGED";

    @SuppressWarnings("deprecation")
    public static void main(String[] args) throws Exception {
        if (!"Q25".equals(Build.DEVICE) || Process.myUid() != 2000 || args.length != 2
                || !args[0].matches("C2:46:43:33:4B:[0-9A-F]{2}")
                || !args[1].matches("C2:46:43:33:4B:[0-9A-F]{2}") || args[0].equals(args[1])) {
            throw new IllegalArgumentException("Expected two distinct trial addresses on the Q25 ADB shell");
        }
        // app_process has no application bootstrap. Initialize the Bluetooth
        // service manager inside this process before using the framework API.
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
        BluetoothAdapter adapter = shell.getSystemService(BluetoothManager.class).getAdapter();
        if (shell.checkSelfPermission(PRIVILEGED) != android.content.pm.PackageManager.PERMISSION_GRANTED
                || adapter == null || !adapter.isEnabled()) {
            throw new IllegalStateException("Q25 shell Bluetooth privilege or adapter unavailable");
        }

        BroadcastReceiver receiver = new BroadcastReceiver() {
            @Override public void onReceive(Context context, Intent intent) {
                BluetoothDevice peer = intent.getParcelableExtra(BluetoothDevice.EXTRA_DEVICE, BluetoothDevice.class);
                if (peer == null) {
                    return;
                }
                String side;
                if (args[0].equals(peer.getAddress())) {
                    side = "left";
                } else if (args[1].equals(peer.getAddress())) {
                    side = "right";
                } else {
                    return;
                }
                String action = intent.getAction();
                if (BluetoothDevice.ACTION_PAIRING_REQUEST.equals(action)
                        && intent.getIntExtra(BluetoothDevice.EXTRA_PAIRING_VARIANT, -1) == CONSENT) {
                    BluetoothDevice target = adapter.getRemoteDevice(peer.getAddress());
                    if (target.getBondState() == BluetoothDevice.BOND_BONDING) {
                        System.out.println(side + " confirmation=" + target.setPairingConfirmation(true));
                    }
                } else if (BluetoothDevice.ACTION_BOND_STATE_CHANGED.equals(action)) {
                    System.out.println(side + " bond_state=" + intent.getIntExtra(BluetoothDevice.EXTRA_BOND_STATE, -1));
                }
            }
        };
        IntentFilter filter = new IntentFilter(BluetoothDevice.ACTION_PAIRING_REQUEST);
        filter.addAction(BluetoothDevice.ACTION_BOND_STATE_CHANGED);
        shell.registerReceiver(receiver, filter, PRIVILEGED, null, Context.RECEIVER_EXPORTED);

        Handler handler = new Handler(Looper.getMainLooper());
        Runnable stop = () -> {
            shell.unregisterReceiver(receiver);
            System.exit(0);
        };
        handler.postDelayed(stop, 240_000);
        Thread input = new Thread(() -> {
            try {
                while (System.in.read() != -1) {
                    // The runner holds stdin open for the trial.
                }
            } catch (java.io.IOException ignored) {
                // An interrupted ADB session also ends the listener.
            } finally {
                handler.post(stop);
            }
        }, "trial-connection");
        input.setDaemon(true);
        input.start();
        System.out.println("ready");
        Looper.loop();
    }
}
