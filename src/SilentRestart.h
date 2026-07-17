#pragma once

// ESP.restart() with an RTC_NOINIT flag that survives the reboot, so setup()
// skips the boot splash and routes straight to a destination. Used to clear
// heap fragmentation accumulated during a wifi session.

void silentRestart();              // home screen (page 1)
void silentRestartToReader();      // currently-open EPUB (APP_STATE.openEpubPath)
void silentRestartToHomeNews();    // home news page (after news sync wifi teardown)
void silentRestartToHomeWordle();  // home wordle page (after word fetch wifi teardown)
