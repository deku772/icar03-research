package com.icar03.harden;

import android.app.Activity;
import android.os.Bundle;

/**
 * Only exists so the package leaves the "stopped" state once after install,
 * which is required for BOOT_COMPLETED delivery. It also applies the rule
 * immediately, so no reboot is needed after installing.
 */
public class MainActivity extends Activity {

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        Thread t = new Thread(new Runnable() {
            @Override
            public void run() {
                BootReceiver.applyNow(20000L);
            }
        }, "icar03-harden-now");
        t.setDaemon(true);
        t.start();
        finish();
    }
}
