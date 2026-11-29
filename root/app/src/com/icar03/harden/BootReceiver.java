package com.icar03.harden;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.util.Log;

import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.Socket;

/**
 * Applies the loopback-only firewall rule for the vendor's telnetd.
 *
 * Background: /vendor and /system are read-only at the block layer (vdc ro=1, vda ro=1),
 * so /vendor/bin/mount_nfs.sh cannot be patched. That script runs
 *     busybox telnetd -l /system/bin/sh
 * as root at late_start on every boot, listening on [::]:23 with no authentication.
 * /data is the only writable persistent storage, and the only boot hook reachable
 * from it is an app with BOOT_COMPLETED. This connects to that root shell over
 * loopback and drops all non-loopback traffic to port 23.
 */
public class BootReceiver extends BroadcastReceiver {

    private static final String TAG = "ICAR03HARDEN";
    private static final int PORT = 23;

    private static final String CMD =
            "export PATH=/vendor/bin:/system/bin\n"
          + "/system/bin/iptables -C INPUT -p tcp --dport 23 ! -i lo -j DROP 2>/dev/null"
          + " || /system/bin/iptables -I INPUT -p tcp --dport 23 ! -i lo -j DROP\n"
          + "{ echo \"[$(date)] harden applied, uptime=$(cut -d' ' -f1 /proc/uptime)\";"
          + " /system/bin/iptables -L INPUT -n | head -6; } > /data/local/tmp/icar03_harden.log 2>&1\n"
          + "exit\n";

    @Override
    public void onReceive(Context context, Intent intent) {
        final PendingResult pending = goAsync();
        Thread t = new Thread(new Runnable() {
            @Override
            public void run() {
                try {
                    applyNow(180000L);
                } finally {
                    pending.finish();
                }
            }
        }, "icar03-harden");
        t.setDaemon(true);
        t.start();
    }

    /**
     * Connects to 127.0.0.1:23 and drops the rule.
     * telnetd is started by init at late_start; retry until it answers.
     *
     * @param timeoutMs how long to keep retrying
     * @return true if the command was handed to the root shell
     */
    static boolean applyNow(long timeoutMs) {
        final long deadline = System.currentTimeMillis() + timeoutMs;
        int attempt = 0;
        while (System.currentTimeMillis() < deadline) {
            attempt++;
            Socket s = new Socket();
            try {
                s.connect(new InetSocketAddress("127.0.0.1", PORT), 3000);
                OutputStream os = s.getOutputStream();
                os.write(CMD.getBytes("UTF-8"));
                os.flush();
                Thread.sleep(1500);
                Log.i(TAG, "harden command sent on attempt " + attempt);
                return true;
            } catch (Throwable tr) {
                Log.w(TAG, "attempt " + attempt + " failed: " + tr);
            } finally {
                try { s.close(); } catch (Throwable ignored) { }
            }
            try {
                Thread.sleep(3000);
            } catch (InterruptedException ie) {
                return false;
            }
        }
        Log.e(TAG, "gave up after " + attempt + " attempts");
        return false;
    }
}
