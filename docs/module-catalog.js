"use strict";

const moduleCatalog=(()=>{
  const offline = "m23-opencfw-offline-fixtures-dec04.json";
  const daily = "m23-installed-hybrid-daily-capture.json";
  const fullDaily = "m23-installed-full-panel-retained-dec04.json";
  const retainedWake = "m23-mac-retained-split-wake-dec04.json";
  const macRam = "m23-mac-opencfw-ram-dec04.json";
  const wearerVoice = "hardware-q25-mono-wearer-signoff-fixed-dec02.json";
  const nabu = "hardware-linux-okay-nabu-wake-039.json";
  const variant = (name, status, note, evidence, revision = null) => ({
    name, status, note, evidence, revision
  });
  const modules = {
    ble:{name:"BLE & bonds",choices:{
      persistent:variant("Persistent MRAM bonds","hardware","Installed temples reconnected after reboot and survived bond replacement. Both journals were preserved through the Daily upgrade.",fullDaily,"ble-r2"),
      ram:variant("Temporary RAM identity","limited","The build uses a RAM pairing configuration without the installed MRAM journal.",offline,"ble-r1"),
      seeded:variant("Installed identity with RAM-seeded bonds","hardware","The Mac seeded existing development bonds into RAM and authenticated without pairing again.",macRam,"ble-ram-seeded")}},
    touch:{name:"Touch & motion",choices:{
      headup:variant("Touch + head-up wake","hardware","Connected touch and calibrated head-up wake. Trial 120 checked false-wake rejection and rearming.", "hardware-linux-q25-head-up-classifier-120.json","touch-r3"),
      fallback:variant("Touch + head-up + connected fallback","hardware","The installed recipe enables connected double-tap fallback in addition to the shared touch and head-up driver.","hardware-linux-integrated-wake-fallback-038.json","touch-r4"),
      motionOff:variant("Touch only","hardware","The Okay Nabu RAM recipe explicitly disabled head-up wake.",nabu,"touch-only")}},
    render:{name:"Display rendering",choices:{
      retained:variant("Full-panel retained split wake","hardware","The installed 640×480 build stages both lenses before PRESENT. A changed raster uses the prelude and a fresh upload.",fullDaily,"display-r2"),
      hybrid:variant("Hack + raster cache","hardware","Cold loads render fixed Hack labels locally. Warm reopens use the raster cache.",daily,"display-r1"),
      changedBands:variant("Changed-band uploads","limited","The worn Mac fixture halved writes for the matched awake workload. Reconnect and wake coverage remain open.","m23-mac-full-vs-changed-bands-dec04.json","display-bands"),
      combined:variant("Combined cached PRESENT","limited","The worn Mac fixture reduced wake writes but widened the worst lens ACK gap. A one-sided miss can update one lens early.","m23-mac-combined-cached-wake-dec04.json","display-combined"),
      straight:variant("Legacy frame path","offline","The documented fixture build omitted the scene cache and predates the full-panel receiver.",offline,"display-legacy")}},
    power:{name:"Case & battery",choices:{
      reply:variant("Bilateral case responder","hardware","Both temples reply to wired case polls. The BLE case battery query is a separate feature.",daily,"case-r1"),
      relay:variant("Responder + battery relay","limited","Right temple forwards fresh case battery and charging data. The Mac RAM trial captured a valid full reply and an empty undocked reply.",macRam,"case-r2"),
      relayHost:variant("Responder + battery relay (host build)","offline","The compiled pair adds the case relay. Five ATT replies passed in the host fixture.",offline,"case-r2")}},
    wake:{name:"Wake word",choices:{
      none:variant("Spoken wake inactive","hardware","The documented Daily recipe omits the experimental spoken-wake runtime.",fullDaily,"wake-off"),
      nabu:variant("Okay Nabu · Apollo510","limited","Hardware trial woke both displays and started voice input. The recording later encountered packet loss and a reconnect.",nabu,"wake-nabu"),
      capri:variant("Hey Capri v2 · GX8002B","offline","CachyOS compiled the native model and compared it with TFLite on held-out audio. Verification is at host scope.","gx8002-hey-capri-recordings-replay.json","wake-capri")}},
    audio:{name:"Microphone audio",choices:{
      none:variant("No live mic option","hardware","The documented Daily recipe omits the standalone live GX8002 audio option.",fullDaily,"audio-off"),
      mono:variant("GX8002 mono + LC3 · host fixture","offline","CachyOS exercised DMA bank ownership and compiled the live mono option into the RAM pair.",offline,"audio-mono"),
      monoMac:variant("GX8002 mono + LC3 · Mac RAM","limited","The Mac observed continuous temple DMA production. The Android fixture received five groups and failed its 20-group check.",macRam,"audio-mono"),
      trial:variant("GX8002 mono · wake trial","limited","The RAM wake trial enabled live microphone capture, then observed packet losses during spoken wake.",nabu,"audio-nabu")}},
    light:{name:"Auto-brightness",choices:{
      daily:variant("Tuned Daily curve + ALS log","hardware","Right-temple sensor drives synchronized brightness. Daily logged lux and the applied level.",fullDaily,"light-daily"),
      referencePanel:variant("openCFW curve + JBD4010 outputs","offline","RAM candidate pairs the upstream nominal curve with calibrated-maximum luminance and separate current output. The 7,100 test input is uncalibrated.","m23-opencfw-jbd4010-outputs-dec04.json","light-opencfw-output"),
      nominal:variant("openCFW nominal curve · host fixture","offline","35% minimum on the shared luminance driver. The host fixture matched 20,002 curve inputs.",offline,"light-nominal"),
      nominalMac:variant("openCFW nominal curve · Mac RAM","limited","Both panels applied matching 2,400 and 2,954 luminance codes. Visible matching across a controlled light range remains open.",macRam,"light-nominal"),
      off:variant("Auto-brightness disabled","hardware","The Okay Nabu RAM recipe explicitly disabled live auto-brightness.",nabu,"light-off")}},
    panel:{name:"Lens panels",choices:{
      black:variant("Startup black + crystal waits","hardware","Both panels receive a full black frame before the offset sweep. The crystal-clock timing changes preserve the 480-row startup black.","hardware-mac-q25-trial-023-crystal-panel.json","panel-r2")}}
  };
  const builds = {
    daily:{name:"Daily full-panel · b5bb6f0",short:"Daily full-panel",scope:"Documented install",choices:{ble:"persistent",touch:"fallback",render:"retained",power:"reply",wake:"none",audio:"none",light:"daily",panel:"black"}},
    hybrid:{name:"Daily hybrid · 3c1f318",short:"Daily hybrid",scope:"Earlier install",choices:{ble:"persistent",touch:"fallback",render:"hybrid",power:"reply",wake:"none",audio:"none",light:"daily",panel:"black"}},
    offline:{name:"Offline RAM · 9d8c636",short:"Offline RAM",scope:"Compiled RAM pair",choices:{ble:"ram",touch:"headup",render:"straight",power:"relayHost",wake:"none",audio:"mono",light:"nominal",panel:"black"}},
    mac:{name:"Mac integrated RAM · 9d8c636",short:"Mac RAM",scope:"Physical RAM · seeded bonds",choices:{ble:"seeded",touch:"headup",render:"straight",power:"relay",wake:"none",audio:"monoMac",light:"nominalMac",panel:"black"}},
    nabu:{name:"Okay Nabu · RAM 039",short:"RAM 039",scope:"Physical RAM trial",choices:{ble:"ram",touch:"motionOff",render:"straight",power:null,wake:"nabu",audio:"trial",light:"off",panel:"black"}}
  };
  const revision = (id, title, scope, note, source, evidence) => ({id,title,scope,note,source,evidence});
  const entry = (title, note, evidence) => ({title,note,evidence});

  modules.ble.history = [
    revision("ble-r1","Temporary RAM pairing","Physical RAM","Temporary pair identities were used for Lab trials. The build does not use the installed MRAM journal.","1534c4e",nabu),
    revision("ble-r2","Two-slot MRAM bonds","Installed hardware","Both temples reconnected after individual and bilateral reboots. Replacement bonds also survived reboot.","7bd4659","hardware-linux-q25-persistent-bond-reboot-135.json"),
    revision("ble-ram-seeded","RAM-seeded development identity","Physical Mac RAM","The paired identity and bond records were seeded for the temporary RAM run.","9d8c636",macRam)
  ];
  modules.ble.lineage = "One bond-store interface serves temporary RAM and persistent MRAM. The Mac seeded run is a bench configuration. Keep installed MRAM as the Daily baseline.";
  modules.ble.work = {
    done:[entry("Reconnect using replacement bonds","After forgetting and re-pairing, both installed temples rebooted and delivered a fresh stereo frame.","hardware-linux-q25-installed-bond-replacement-140.json")],
    needs:[entry("Check reconnect after switching between RAM and installed Daily","Cycling Q25 Bluetooth recovered Home on both builds in a physical test. The first connection failure remains undiagnosed.","module-console-ram-live-dec04.json"),entry("Compare Daily reconnect and idle behavior","Use the Daily journal to separate seated and undocked transitions.",fullDaily)]
  };

  modules.touch.history = [
    revision("touch-r1","Qualified touch bus and UART0 relay","Physical RAM","Both temples delivered taps through the integrated IOM5 and UART0 path.","f6e024d","hardware-linux-q25-touch-uart0-mux-default-072.json"),
    revision("touch-r2","Swipe direction parity","Physical RAM","Toward the lens scrolls up. Toward the ear scrolls down on both temples.","9065084","hardware-linux-q25-touch-swipe-parity-076.json"),
    revision("touch-r3","Calibrated head-up on connected builds","Physical RAM","Rejected shoulder tilt and returning to level. Positive looks still woke stereo and rearmed on suspend.","6528658","hardware-linux-q25-head-up-classifier-120.json"),
    revision("touch-r4","Connected touch wake fallback","Physical RAM","Both temples woke on first attempt with CLAIM or READY withheld. The installed recipe enables this path.","3a0194c","hardware-linux-integrated-wake-fallback-038.json"),
    revision("touch-only","Touch with head-up disabled","Physical RAM","Diagnostic configuration for isolating spoken wake while keeping touch active.","1534c4e",nabu)
  ];
  modules.touch.lineage = "The touch bus, relay, swipe mapping and head-up classifier accumulate in the connected driver. Head-up can be disabled independently for diagnostics.";
  modules.touch.work = {
    done:[entry("Verify wake fallback and normal Home recovery","Both temples woke with CLAIM or READY withheld, then normal wake restored Home.","hardware-linux-integrated-wake-fallback-038.json")]
  };

  modules.render.history = [
    revision("display-legacy","Legacy standalone frame path","Physical RAM","Frame delivery predates the full-panel receiver and the hybrid System menu cache.","9d8c636",macRam),
    {
      id:"display-r1", title:"Hack labels and raster cache", scope:"Installed hardware",
      note:"The earlier Daily build used the hybrid renderer with a warm raster cache.",
      source:"3c1f318", evidence:daily
    },
    {
      id:"display-r2", title:"Full-panel retained split wake", scope:"Installed hardware",
      note:"The installed 640 × 480 build negotiated retained wake. The wearer confirmed the launcher returned on both lenses after a changed-raster fallback.",
      source:"b5bb6f0", evidence:fullDaily
    },
    revision("display-bands","Changed-band uploads","Physical Mac RAM","Twelve matched awake updates per mode produced identical full-panel rasters. Changed-band uploads reduced display writes from 32 to 16.","f862c64","m23-mac-full-vs-changed-bands-dec04.json"),
    revision("display-combined","Combined cached PRESENT","Physical Mac RAM","Two display writes instead of four. The worst raw lens ACK gap increased from 14 ms to 74 ms.","503bd19","m23-mac-combined-cached-wake-dec04.json")
  ];
  modules.render.lineage = "The installed full-panel path stages both eyes and reuses retained rasters. The earlier hybrid presets track local Hack rendering separately. Changed-band and combined PRESENT experiments remain separate.";
  modules.render.work = {
    done:[
      {title:"Verify the full 640 × 480 frame", note:"The Mac RAM test showed the perimeter and markers outside the previous crop on both lenses.",evidence:"m23-full-panel-edge-mac-dec04.json"},
      {title:"Measure cached wake with a valid session", note:"Three Mac RAM wakes reached the final stereo app ACK in 204 ms median (199–240 ms). The single archived Rev 45 wake took 229 ms.",revision:"display-r2",evidence:retainedWake},
      {title:"Verify installed wake with a changed frame", note:"The wearer saw both lenses return. Prelude fallback and repaint reached the final stereo app ACK in 804 ms on this wake.",revision:"display-r2",evidence:fullDaily}
    ],
    needs:[
      {title:"Measure repeated installed wakes in Daily", note:"Report valid-cache and prelude-fallback samples separately. Record time to final ACK for each lens.",revision:"display-r2",evidence:fullDaily},
      {title:"Verify the full-panel launcher and driving layout together", note:"The edge-marker test covered full-panel geometry. Combined acceptance still needs a wearer check.",evidence:"m23-full-panel-edge-mac-dec04.json"}
    ],
    planned:[
      {title:"Show display timing in the console", note:"Use the Daily export to show each lens’s ACK timing with the wake path and build revision."}
    ],
    possible:[
      {title:"Evaluate changed-band uploads", note:"Compare write count and stereo ACK timing with a matched full-raster control.",evidence:"m23-mac-full-vs-changed-bands-dec04.json"}
    ]
  };
  modules.power.history = [
    {
      id:"case-r1", title:"Bilateral wired responder", scope:"Installed hardware",
      note:"Both temples answer addressed case polls. The seated pair delivered a fresh frame after the idle hold.",
      source:"f7df1f1", evidence:"m23-installed-case-responder-dec03.json"
    },
    {
      id:"case-r2", title:"Case battery query relay", scope:"Physical RAM · protocol",
      note:"The host fixture checked five replies. The Mac trace confirmed a full docked reply, dock-only replies, and an empty undocked reply. App display and sample age remain open.",
      source:"9d8c636", evidence:"m23-mac-opencfw-ram-dec04.json"
    }
  ];
  modules.power.lineage = "The relay extends the existing bilateral case responder with a right-temple BLE query. Keep the responder in Daily until the relay passes app display and sample-age checks.";
  modules.power.work = {
    done:[
      {title:"Keep the wired case poll alive on both temples", note:"Installed qualification passed the seated hold.",revision:"case-r1"},
      {title:"Return case battery percentage and charge state", note:"A valid full response and an empty undocked response passed on the Mac RAM pair.",revision:"case-r2"}
    ],
    needs:[
      {title:"Verify the case battery in regular Faceclaw", note:"Compare the shown percentage and charge status with a valid reply while seated, then verify removal."},
      {title:"Measure sample age at the query", note:"The Mac trace included dock-only replies while seated. Correlate the last wired poll with each BLE query."}
    ],
    planned:[
      {title:"Show case and temple identity in the console", note:"Add a read-only case adapter and identify what each temple is running when evidence is available."}
    ],
    possible:[
      {title:"Evaluate case lid and unsolicited updates", note:"Compare app behavior in lid and charge transitions before extending the current query-only relay."}
    ]
  };
  modules.wake.history = [
    revision("wake-off","Spoken wake omitted","Installed hardware","The documented Daily application omits a spoken model.","b5bb6f0",fullDaily),
    revision("wake-nabu","Okay Nabu on Apollo510","Physical RAM","The wearer triggered both lenses and Faceclaw Listening. Later recording dropped groups and reconnected.","b980549",nabu),
    revision("wake-capri","Hey Capri v2 on GX8002B","Host replay","Native simulation matched TFLite on five positives and eleven negatives at the tested cutoffs.","0d857df","gx8002-hey-capri-recordings-replay.json")
  ];
  modules.wake.lineage = "Apollo510 Okay Nabu and GX8002B Hey Capri are alternative inference paths. They can share the Faceclaw wake event contract when the device integration is ready.";
  modules.wake.work = {
    done:[entry("Compare the native model with TFLite on the held-out set","The two models matched wake decisions at both tested cutoffs.","gx8002-hey-capri-recordings-replay.json")],
    needs:[entry("Verify GX8002B inference on the right temple","Physical inference, false accepts in daily use and standby power are unverified.")]
  };

  modules.audio.history = [
    revision("audio-off","Live mic omitted","Installed hardware","The standard Daily recipe omits the experimental live microphone build option.","b5bb6f0",fullDaily),
    revision("audio-nabu","Mono capture in the spoken-wake trial","Physical RAM","Started capture after spoken wake. The timeout window lost audio groups.","b980549",nabu),
    revision("audio-speech","Regular Lab mono speech sign-off","Physical RAM","Short and long phrases rendered correctly on both displays with the fixed companion APK.","8a4dad0",wearerVoice),
    revision("audio-mono","Mono DMA and LC3 replay","Host fixture and physical Mac RAM","Host replay preserved bank A while B completed. The Mac captured 1,903 continuous DMA and LC3 groups at the temple. The Android fixture stopped after five arrivals.","9d8c636",macRam)
  ];
  modules.audio.lineage = "One mono GX8002 and LC3 path underlies speech sign-off and the DMA checks. The fixed speech trial depended on its matching companion APK and link policy. Stereo remains an experiment.";
  modules.audio.work = {
    done:[entry("Sign off wearer speech","Both phrases were confirmed on both lenses with regular Faceclaw Lab Mode.",wearerVoice),entry("Exercise DMA ownership on the host","Two modeled completions reached the encoder in order. A coalesced pending bit left one block unread.",offline)],
    needs:[entry("Verify back-to-back completions in live capture","Deliberately delay the poll and correlate temple counters with phone arrival.",macRam)]
  };

  modules.light.history = [
    revision("light-r1","Synchronized panel luminance","Physical RAM","Matching levels committed on both panels using the right sensor and the qualified panel update sequence.","83c3d01","hardware-q25-live-panel-luminance-dec02.json"),
    revision("light-daily","Tuned curve and Daily ALS reporting","Installed hardware","Daily recorded lux and applied brightness while keeping the synchronized luminance path.","3c1f318",daily),
    revision("light-nominal","OpenCFW nominal curve on shared panel driver","Host fixture and physical Mac RAM","The host matched 20,002 inputs. Both Mac RAM panels read back the same brightness codes over a limited lux range.","9d8c636",macRam),
    revision("light-opencfw-output","openCFW JBD4010 output conversion","Host reference and RAM build","The nominal curve and output converter matched pinned upstream C. Per-eye calibration and visible behavior are unverified.","f1abcad","m23-opencfw-jbd4010-outputs-dec04.json"),
    revision("light-off","Ambient updates disabled","Physical RAM","The spoken-wake build disabled the live ALS path for the trial.","1534c4e",nabu)
  ];
  modules.light.lineage = "Daily and nominal are alternative curves on one synchronized luminance driver. The installed curve uses 2,400–4,800. The separate Rev 45 luminance guard is 7,100, and the current-code guard is 36.";
  modules.light.work = {
    done:[entry("Verify bilateral luminance updates","Both lenses stayed visible and brightened and dimmed together.","hardware-q25-live-panel-luminance-dec02.json")],
    needs:[entry("Check installed Daily readability in daylight","The wearer reported unreadable displays. The Q25 recorded 100% at 160 approximate lux. That setting maps to 4,800 in the verified firmware.","m23-daily-daylight-brightness-dec04.json"),entry("Compare the curves across controlled light levels","Mac RAM register readback passed from 0–4.40 lux. Wider-range visible comparison remains open.",macRam)]
  };

  modules.panel.history = [
    revision("panel-r1","Black frame before the offset sweep","Physical RAM","The local bilateral build cleared both static bands on both lenses.","edbbb85","hardware-stereo-panel-startup-black.json"),
    revision("panel-r2","Crystal-clock panel waits","Physical Mac RAM","Trial 023 measured about 178 ms per eye and preserved the full 480-row startup-black sequence.","0b63200","hardware-mac-q25-trial-023-crystal-panel.json")
  ];
  modules.panel.lineage = "The timing fix builds on the startup black frame. Panel startup and luminance limits belong in the shared panel driver independently of the display renderer.";
  modules.panel.work = {
    done:[entry("Preserve startup black with cached wake","Both temples retained the 480-row startup-black signature in the Mac retained-wake test.",retainedWake)]
  };

  const revisionTimes = {
    "ble-r1": "2026-12-02T22:25:35-06:00",
    "ble-r2": "2026-11-30T23:35:41-06:00",
    "ble-ram-seeded": "2026-12-04T09:05:33-06:00",
    "touch-r1": "2026-11-29T15:29:00-06:00",
    "touch-r2": "2026-11-29T16:12:19-06:00",
    "touch-r3": "2026-11-30T21:42:03-06:00",
    "touch-r4": "2026-12-02T22:11:37-06:00",
    "touch-only": "2026-12-02T22:25:35-06:00",
    "display-legacy": "2026-12-04T09:05:33-06:00",
    "display-r1": "2026-12-03T23:51:48-06:00",
    "display-r2": "2026-12-04T14:55:10-06:00",
    "display-bands": "2026-12-04T11:54:54-06:00",
    "display-combined": "2026-12-04T13:42:06-06:00",
    "case-r1": "2026-12-03T21:45:01-06:00",
    "case-r2": "2026-12-04T09:05:33-06:00",
    "wake-off": "2026-12-04T14:55:10-06:00",
    "wake-nabu": "2026-12-02T22:48:10-06:00",
    "wake-capri": "2026-12-04T09:53:29-06:00",
    "audio-off": "2026-12-04T14:55:10-06:00",
    "audio-nabu": "2026-12-02T22:48:10-06:00",
    "audio-speech": "2026-12-02T20:02:52-06:00",
    "audio-mono": "2026-12-04T09:05:33-06:00",
    "light-r1": "2026-12-02T21:45:25-06:00",
    "light-daily": "2026-12-03T23:51:48-06:00",
    "light-nominal": "2026-12-04T09:05:33-06:00",
    "light-opencfw-output": "2026-12-04T16:29:57-06:00",
    "light-off": "2026-12-02T22:25:35-06:00",
    "panel-r1": "2026-11-26T00:43:10-06:00",
    "panel-r2": "2026-11-26T14:54:39-06:00"
  };
  const buildTimes = {
    "nabu": "2026-12-02T22:48:10-06:00",
    "hybrid": "2026-12-03T23:51:48-06:00",
    "offline": "2026-12-04T09:05:33-06:00",
    "mac": "2026-12-04T09:05:33-06:00",
    "daily": "2026-12-04T14:55:10-06:00"
  };
  return {modules,builds,revisionTimes,buildTimes};
})();
