"use strict";

const moduleCatalog=(()=>{
  const offline = "m23-opencfw-offline-fixtures-dec04.json";
  const daily = "m23-installed-hybrid-daily-capture.json";
  const fullDaily = "m23-installed-full-panel-retained-dec04.json";
  const retainedWake = "m23-mac-retained-split-wake-dec04.json";
  const nabu = "hardware-linux-okay-nabu-wake-039.json";
  const variant = (name, status, note, evidence, revision = null) => ({
    name, status, note, evidence, revision
  });
  const modules = {
    ble:{name:"BLE & bonds",choices:{
      persistent:variant("Persistent bonds","hardware","Two temple bond journals were preserved through the documented Daily upgrade.",daily),
      ram:variant("RAM test identity","limited","Bench pairing configuration. Reboot persistence is outside this snapshot.",offline)}},
    touch:{name:"Touch & motion",choices:{
      headup:variant("Touch + head-up wake","hardware","Connected input path with both touchpads and the standalone head-up classifier.","../RUNBOOK.md#2164-reject-false-head-up-wakes-and-rearm-on-suspend"),
      motionOff:variant("Touch only","hardware","The Okay Nabu RAM recipe explicitly disabled head-up wake.",nabu)}},
    render:{name:"Display rendering",choices:{
      retained:variant("Full-panel retained split wake","hardware","The installed 640×480 build stages both lenses before PRESENT. A changed raster uses the prelude and a fresh upload.",fullDaily,"display-r2"),
      hybrid:variant("Hack + raster cache","hardware","Cold loads render fixed Hack labels locally. Warm reopens use the raster cache.",daily,"display-r1"),
      straight:variant("Standalone frame path","offline","Default frame delivery in the documented fixture build. The scene cache was omitted.",offline)}},
    power:{name:"Case & battery",choices:{
      reply:variant("Bilateral case responder","hardware","Both temples reply to wired case polls. The BLE case battery query is a separate feature.",daily,"case-r1"),
      relay:variant("Responder + battery relay","limited","Right temple forwards fresh case battery and charging data. The Mac RAM trial captured a valid full reply and an empty undocked reply.","m23-mac-opencfw-ram-dec04.json","case-r2")}},
    wake:{name:"Wake word",choices:{
      none:variant("Spoken wake inactive","hardware","The documented Daily application omitted the experimental spoken-wake runtime.",daily),
      nabu:variant("Okay Nabu · Apollo510","limited","Hardware trial woke both displays and started voice input. The recording later encountered packet loss and a reconnect.",nabu),
      capri:variant("Hey Capri v2 · GX8002B","offline","CachyOS compiled the native model and compared it with TFLite on held-out audio. Verification is at host scope.","gx8002-hey-capri-recordings-replay.json")}},
    audio:{name:"Microphone audio",choices:{
      none:variant("No live mic option","hardware","The documented Daily application omitted the standalone live GX8002 audio option.",daily),
      mono:variant("GX8002 mono + LC3","offline","Right-temple mono capture was compiled into the December 4 RAM candidate. Physical mic trials are recorded separately.",offline),
      trial:variant("GX8002 mono · wake trial","limited","The RAM wake trial enabled live microphone capture, then observed packet losses during spoken wake.",nabu)}},
    light:{name:"Auto-brightness",choices:{
      daily:variant("Tuned Daily curve + ALS log","hardware","Right-temple sensor drives synchronized brightness. The documented Daily rehearsal recorded lux and the applied level.",daily),
      nominal:variant("openCFW nominal curve","offline","35% minimum using the reference curve, mapped through openFCLW’s synchronized panel luminance driver.",offline),
      off:variant("Auto-brightness disabled","hardware","The Okay Nabu RAM recipe explicitly disabled live auto-brightness.",nabu)}},
    panel:{name:"Lens panels",choices:{
      black:variant("Startup black frame","hardware","Both panels receive a full black frame before the offset sweep. The hardware checks cleared the static bands.",null)}}
  };
  const builds = {
    daily:{name:"Daily full-panel · b5bb6f0",short:"Daily full-panel",scope:"Documented install",choices:{ble:"persistent",touch:"headup",render:"retained",power:"reply",wake:"none",audio:"none",light:"daily",panel:"black"}},
    hybrid:{name:"Daily hybrid · 3c1f318",short:"Daily hybrid",scope:"Earlier install",choices:{ble:"persistent",touch:"headup",render:"hybrid",power:"reply",wake:"none",audio:"none",light:"daily",panel:"black"}},
    offline:{name:"Offline RAM · 9d8c636",short:"Offline RAM",scope:"Compiled RAM pair",choices:{ble:"ram",touch:"headup",render:"straight",power:"relay",wake:"none",audio:"mono",light:"nominal",panel:"black"}},
    nabu:{name:"Okay Nabu · RAM 039",short:"RAM 039",scope:"Physical RAM trial",choices:{ble:"ram",touch:"motionOff",render:null,power:null,wake:"nabu",audio:"trial",light:"off",panel:"black"}}
  };
  modules.render.history = [
    {
      id:"display-r1", title:"Hack labels and raster cache", scope:"Installed hardware",
      note:"The earlier Daily build used the hybrid renderer with a warm raster cache.",
      source:"3c1f318", evidence:daily
    },
    {
      id:"display-r2", title:"Full-panel retained split wake", scope:"Installed hardware",
      note:"The installed 640 × 480 build negotiated retained wake. The wearer confirmed the launcher returned on both lenses after a changed-raster fallback.",
      source:"b5bb6f0", evidence:fullDaily
    }
  ];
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
  return {modules,builds};
})();
