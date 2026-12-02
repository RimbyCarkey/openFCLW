import android.bluetooth.BluetoothAdapter;
import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothGatt;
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
    private static final Pattern CONSENT_CONTEXT = Pattern.compile(
            "android\\.bluetooth\\.device\\.extra\\.PAIRING_CONTEXT=([01])[,}]");
    private static final Pattern AGE = Pattern.compile("dispatchTime=-(?:(\\d+)s)?(\\d+)ms\\b");

    private static void confirmRequests(BluetoothDevice[] targets, Set<String> seen, int[] confirmed,
                                        int single, boolean baseline)
            throws Exception {
        java.lang.Process dump = new ProcessBuilder("dumpsys", "-t", "2", "activity", "broadcasts").start();
        try (BufferedReader lines = new BufferedReader(new InputStreamReader(dump.getInputStream()))) {
            String token = null;
            String peer = null;
            boolean consent = false;
            int context = -1;
            boolean bluetooth = false;
            String line;
            while ((line = lines.readLine()) != null) {
                line = line.trim();
                if (line.startsWith("BroadcastRecord{")) {
                    Matcher request = REQUEST.matcher(line);
                    token = request.matches() ? request.group(1) : null;
                    peer = null;
                    consent = false;
                    context = -1;
                    bluetooth = false;
                    if (token != null && (baseline || seen.contains(token))) {
                        seen.add(token);
                        token = null;
                    }
                } else if (token != null && line.startsWith("extras:")) {
                    Matcher device = PEER.matcher(line);
                    peer = device.find() ? device.group(1) : null;
                    consent = CONSENT.matcher(line).find();
                    Matcher consentContext = CONSENT_CONTEXT.matcher(line);
                    if (consentContext.find()) context = Integer.parseInt(consentContext.group(1));
                } else if (token != null && CALLER.matcher(line).matches()) {
                    bluetooth = true;
                } else if (token != null && line.contains("dispatchTime=")) {
                    Matcher age = AGE.matcher(line);
                    if (peer != null && consent && bluetooth && age.find()
                            && (age.group(1) == null || Integer.parseInt(age.group(1)) < 5)) {
                        for (int i = 0; i < targets.length; i++) {
                            if (single >= 0 && (i != single || context < 0)) continue;
                            int mask = single < 0 ? 1 : 1 << context;
                            BluetoothDevice target = targets[i];
                            String address = target.getAddress();
                            // dumpsys masks the prefix. Android gets the full allowlisted address
                            // and confirms it only while that exact device has an active bond.
                            if ((peer.equals(address) || peer.equals("XX:XX:XX:XX:" + address.substring(12)))
                                    && (confirmed[i] & mask) == 0 && target.getBondState() == BluetoothDevice.BOND_BONDING) {
                                seen.add(token);
                                boolean accepted = target.setPairingConfirmation(true);
                                if (accepted) confirmed[i] |= mask;
                                System.out.println(side(i) + " confirmation=" + accepted
                                        + (single < 0 ? "" : " context=" + context));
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

    private static String side(int index) {
        return index == 0 ? "left" : "right";
    }

    @SuppressWarnings("deprecation")
    public static void main(String[] args) throws Exception {
        boolean audioMtu = args.length == 3 && args[2].equals("audio-mtu");
        boolean audioFast = args.length == 3 && args[2].equals("audio-fast-link");
        boolean audioReplay = args.length == 3 && (audioFast || args[2].equals("audio-replay"));
        if (!"Q25".equals(Build.DEVICE) || Process.myUid() != 2000 || (args.length != 2 && args.length != 3)
                || !args[0].matches("C2:46:43:33:4B:[0-9A-F]{2}")
                || !args[1].matches("C2:46:43:33:4B:[0-9A-F]{2}") || args[0].equals(args[1])
                || (args.length == 3 && !args[2].equals("left") && !args[2].equals("right") && !audioMtu && !audioReplay)) {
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

        if (audioReplay) {
            BluetoothDevice right = adapter.getRemoteLeDevice(args[1], BluetoothDevice.ADDRESS_TYPE_RANDOM);
            int bondBefore = right.getBondState();
            boolean received = PairAudioReplay.check(shell, right, audioFast);
            boolean bondUnchanged = bondBefore == right.getBondState();
            System.out.println("right_audio_replay_received=" + received + " bond_unchanged=" + bondUnchanged);
            System.exit(received && bondUnchanged ? 0 : 1);
            return;
        }

        if (audioMtu) {
            // MTU exchange needs no pairing request or app authentication.
            BluetoothDevice right = adapter.getRemoteLeDevice(args[1], BluetoothDevice.ADDRESS_TYPE_RANDOM);
            int bondBefore = right.getBondState();
            int mtu = PairGatt.checkAudioMtu(shell, right);
            boolean bondUnchanged = bondBefore == right.getBondState();
            System.out.println("right_audio_mtu=" + mtu + " bond_unchanged=" + bondUnchanged);
            System.exit(mtu >= 208 && bondUnchanged ? 0 : 1);
            return;
        }

        int single = args.length < 3 ? -1 : (args[2].equals("left") ? 0 : 1);
        BluetoothDevice[] targets = {adapter.getRemoteDevice(args[0]), adapter.getRemoteDevice(args[1])};
        Set<String> seen = new HashSet<>();
        int[] confirmed = new int[targets.length];
        confirmRequests(targets, seen, confirmed, single, true);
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
        if (single >= 0) {
            BluetoothDevice target = adapter.getRemoteLeDevice(args[single], BluetoothDevice.ADDRESS_TYPE_RANDOM);
            BluetoothGatt link = PairGatt.connect(shell, target);
            if (link == null) throw new IllegalStateException("Could not start trial GATT link");
            try {
                poll(targets, seen, confirmed, single, 42_000);
            } finally {
                link.disconnect();
                link.close();
            }
        } else {
            poll(targets, seen, confirmed, single, 240_000);
        }
    }

    private static void poll(BluetoothDevice[] targets, Set<String> seen, int[] confirmed,
                             int single, long duration) throws Exception {
        long deadline = SystemClock.elapsedRealtime() + duration;
        int[] previous = {BluetoothDevice.BOND_NONE, BluetoothDevice.BOND_NONE};
        while (SystemClock.elapsedRealtime() < deadline) {
            boolean pending = false;
            for (int i = 0; i < targets.length; i++) {
                if (single >= 0 && i != single) continue;
                int state = targets[i].getBondState();
                if (state != previous[i]) {
                    System.out.println(side(i) + " bond_state=" + state);
                    previous[i] = state;
                }
                if (single >= 0 && state == BluetoothDevice.BOND_BONDED) {
                    if (confirmed[i] != 3) throw new IllegalStateException("Bond completed without both recorded consents");
                    System.out.println(side(i) + " bond_verified=true");
                    return;
                }
                if (state != BluetoothDevice.BOND_BONDING) {
                    confirmed[i] = 0;
                } else if (confirmed[i] != (single < 0 ? 1 : 3)) {
                    pending = true;
                }
            }
            if (pending) {
                confirmRequests(targets, seen, confirmed, single, false);
            }
            Thread.sleep(400);
        }
        if (single >= 0) throw new IllegalStateException("Timed out waiting for " + side(single) + " bond");
    }
}
