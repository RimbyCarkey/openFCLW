import android.bluetooth.BluetoothDevice;
import android.bluetooth.BluetoothManager;
import android.content.Context;
import android.os.Looper;
import android.os.Process;

/** Use one Android GATT link when the regular Faceclaw session requires a pair. */
public final class MicTimingAndroid {
    public static void main(String[] args) throws Exception {
        Class<?> props = Class.forName("android.os.SystemProperties");
        boolean emulator = "1".equals(props.getMethod("get", String.class).invoke(null, "ro.kernel.qemu"));
        if (!emulator || Process.myUid() != 2000 || args.length != 1
                || !args[0].matches("([0-9A-F]{2}:){5}[0-9A-F]{2}")) {
            throw new IllegalArgumentException("Expected the disposable emulator and a virtual controller address");
        }
        Looper.prepareMainLooper();
        Class<?> activity = Class.forName("android.app.ActivityThread");
        Object main = activity.getMethod("systemMain").invoke(null);
        Context system = (Context) activity.getMethod("getSystemContext").invoke(main);
        Context shell = system.createPackageContext("com.android.shell", 0);
        Class<?> initializer = Class.forName("android.bluetooth.BluetoothFrameworkInitializer");
        if (initializer.getMethod("getBluetoothServiceManager").invoke(null) == null) {
            Class<?> manager = Class.forName("android.os.BluetoothServiceManager");
            initializer.getMethod("setBluetoothServiceManager", manager)
                    .invoke(null, manager.getConstructor().newInstance());
        }
        BluetoothDevice right = shell.getSystemService(BluetoothManager.class)
                .getAdapter().getRemoteDevice(args[0]);
        boolean result = PairAudioReplay.check(shell, right, false);
        System.out.println("single_link_checked=" + result);
        System.exit(result ? 0 : 1);
    }
}
