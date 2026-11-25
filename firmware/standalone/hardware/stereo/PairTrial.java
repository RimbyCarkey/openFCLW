import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothManager;
import android.content.Context;
import android.os.Build;
import android.os.Looper;
import android.os.Process;
import android.os.SystemClock;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.util.HashSet;
import java.util.Set;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

public final class PairTrial {
    private static final String PRIVILEGED = "android.permission.BLUETOOTH_PRIVILEGED";
    private static final Pattern REQUEST = Pattern.compile(
            "^BroadcastRecord\\{(\\w+) android\\.bluetooth\\.device\\.action\\.PAIRING_REQUEST/u0/.*");
    private static final Pattern PEER = Pattern.compile(
            "android\\.bluetooth\\.device\\.extra\\.DEVICE=([0-9A-FX:]+)[,}]");
    private static final Pattern CALLER = Pattern.compile("^caller=com\\.android\\.bluetooth .* uid=1002\\b.*");
    private static final Pattern CONSENT = Pattern.compile(
            "android\\.bluetooth\\.device\\.extra\\.PAIRING_VARIANT=3[,}]");
    private static final Pattern AGE = Pattern.compile("dispatchTime=-(?:(\\d+)s)?(\\d+)ms\\b");

    private static void confirmRequests(BluetoothDevice[] targets, Set<String> seen, boolean[] confirmed,
                                        boolean baseline)
            throws Exception {
        java.lang.Process dump = new ProcessBuilder("dumpsys", "-t", "2", "activity", "broadcasts").start();
        try (BufferedReader lines = new BufferedReader(new InputStreamReader(dump.getInputStream()))) {
            String token = null;
            String peer = null;
            boolean consent = false;
            boolean bluetooth = false;
            String line;
            while ((line = lines.readLine()) != null) {
                line = line.trim();
                if (line.startsWith("BroadcastRecord{")) {
                    Matcher request = REQUEST.matcher(line);
                    token = request.matches() ? request.group(1) : null;
                    peer = null;
                    consent = false;
                    bluetooth = false;
                    if (token != null && (baseline || seen.contains(token))) {
                        seen.add(token);
                        token = null;
                    }
                } else if (token != null && line.startsWith("extras:")) {
                    Matcher device = PEER.matcher(line);
                    peer = device.find() ? device.group(1) : null;
                    consent = CONSENT.matcher(line).find();
                } else if (token != null && CALLER.matcher(line).matches()) {
                    bluetooth = true;
                } else if (token != null && line.contains("dispatchTime=")) {
                    Matcher age = AGE.matcher(line);
                    if (peer != null && consent && bluetooth && age.find()
                            && (age.group(1) == null || Integer.parseInt(age.group(1)) < 5)) {
                        for (int i = 0; i < targets.length; i++) {
                            BluetoothDevice target = targets[i];
                            String address = target.getAddress();
                            // dumpsys masks the prefix. Android gets the full allowlisted address
                            // and confirms it only while that exact device has an active bond.
                            if ((peer.equals(address) || peer.equals("XX:XX:XX:XX:" + address.substring(12)))
                                    && !confirmed[i] && target.getBondState() == BluetoothDevice.BOND_BONDING) {
                                seen.add(token);
                                confirmed[i] = target.setPairingConfirmation(true);
                                System.out.println((i == 0 ? "left" : "right") + " confirmation=" + confirmed[i]);
                            }
                        }
                    }
                    token = null;
                }
            }
        } finally {
            dump.destroy();
        }
    }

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

        BluetoothDevice[] targets = {adapter.getRemoteDevice(args[0]), adapter.getRemoteDevice(args[1])};
        Set<String> seen = new HashSet<>();
        boolean[] confirmed = new boolean[targets.length];
        confirmRequests(targets, seen, confirmed, true);
        Thread input = new Thread(() -> {
            try {
                while (System.in.read() != -1) {
                    // The runner holds stdin open for the trial.
                }
            } catch (java.io.IOException ignored) {
                // An interrupted ADB session also ends the listener.
            } finally {
                System.exit(0);
            }
        }, "trial-connection");
        input.setDaemon(true);
        input.start();

        System.out.println("ready");
        long deadline = SystemClock.elapsedRealtime() + 240_000;
        int[] previous = {BluetoothDevice.BOND_NONE, BluetoothDevice.BOND_NONE};
        while (SystemClock.elapsedRealtime() < deadline) {
            boolean pending = false;
            for (int i = 0; i < targets.length; i++) {
                int state = targets[i].getBondState();
                if (state != previous[i]) {
                    System.out.println((i == 0 ? "left" : "right") + " bond_state=" + state);
                    previous[i] = state;
                }
                if (state != BluetoothDevice.BOND_BONDING) {
                    confirmed[i] = false;
                } else if (!confirmed[i]) {
                    pending = true;
                }
            }
            if (pending) {
                confirmRequests(targets, seen, confirmed, false);
            }
            Thread.sleep(400);
        }
    }
}
