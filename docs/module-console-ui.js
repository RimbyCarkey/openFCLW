"use strict";

(() => {
  const token=document.querySelector('meta[name="openfclw-session"]')?.content;
  if(!token)return;
  const id=name=>document.getElementById(name);
  const navigation=id("bench-nav");
  navigation.href="#bench-heading";
  navigation.textContent="Bench controls";
  const profile=id("bench-profile");
  const status=id("bench-status");
  const history=id("bench-history");
  const caseDisplay=id("bench-case");
  const controls=id("bench-controls");
  const buttons=[...controls.querySelectorAll("[data-job]")];
  const sideText=present=>present?"Seated":"Out";
  const stamp=value=>new Date(value).toLocaleString(undefined,{dateStyle:"medium",timeStyle:"medium"});
  let snapshot={activity:[],busy:false,ram_held:false,ram_built:false};
  let historyKey="";
  let submitting=false;
  let error="";
  let disconnected=false;

  const text=(parent,tag,value)=>{
    const node=document.createElement(tag);
    node.textContent=value;
    parent.append(node);
    return node;
  };

  async function request(path,body){
    const options={headers:{"X-OpenFCLW-Session":token}};
    if(body){
      options.method="POST";
      options.headers["Content-Type"]="application/json";
      options.body=JSON.stringify(body);
    }
    const response=await fetch(path,options);
    const payload=await response.json();
    if(!response.ok)throw new Error(payload.error);
    return payload;
  }

  function updateButtons(){
    const busy=snapshot.busy||submitting||disconnected;
    for(const button of buttons){
      const action=button.dataset.job;
      button.disabled=busy||
        (action==="flash-daily"&&(profile.value!=="daily"||snapshot.ram_held))||
        (action==="identify"&&snapshot.ram_held)||
        (action==="ram-load"&&(profile.value!=="ram"||snapshot.ram_held||!snapshot.ram_built))||
        (action==="ram-return"&&!snapshot.ram_held);
    }
  }

  function render(){
    status.textContent=(disconnected?"Local console connection lost. Reopen it from the app drawer.":error)||(snapshot.busy?"Bench operation running.":
      snapshot.ram_held?"RAM session tracked. Reseat both temples before returning to installed firmware.":
      "Local bench connected. Build profiles use their recorded options.");
    updateButtons();
    const key=JSON.stringify(snapshot.activity);
    if(key===historyKey)return;
    historyKey=key;
    const recentCase=snapshot.activity.findLast(event=>event.result?.case);
    const recentIdentity=snapshot.activity.findLast(event=>event.result?.installed||event.result?.before);
    caseDisplay.hidden=!recentCase;
    caseDisplay.replaceChildren();
    if(recentCase){
      const c=recentCase.result.case;
      const items=[
        "Case "+c.case_version, "Battery "+(c.pct==null?"unknown":c.pct+"%"),
        "Lid "+(c.open==null?"unknown":c.open?"open":"closed"),
        "USB "+(c.usb==null?"unknown":c.usb?"connected":"disconnected"),
        "Left "+sideText(c.left_present), "Right "+sideText(c.right_present),
      ];
      if(c.vol!=null)items.push("Voltage "+c.vol+" mV");
      if(c.cur!=null)items.push("Case current "+c.cur+" (console value)");
      if(c.charging_raw!=null)items.push("Charging status "+c.charging_raw+" (case code)");
      if(c.temp!=null)items.push("Temperature "+c.temp+" (console value)");
      items.push("Read "+stamp(recentCase.finished||recentCase.started));
      if(recentIdentity){
        const found=recentIdentity.result.installed||{...recentIdentity.result.before};
        for(const side of recentIdentity.result.written??[]){
          const bootVerified=recentIdentity.result.verified?.includes(side);
          found[side]=bootVerified?"Daily full-panel":"Daily written, boot unverified";
        }
        items.push("Last identity · left "+found.left+" · right "+found.right);
      }
      for(const item of items)text(caseDisplay,"span",item);
    }
    id("bench-activity").hidden=!snapshot.activity.length;
    history.replaceChildren();
    for(const event of snapshot.activity){
      const result=event.result;
      const item=text(history,"li",stamp(event.started)+" · "+event.name+" · "+event.state);
      if(event.message||result?.message)text(item,"div",event.message||result.message);
      if(result?.current_side)text(item,"div","Last flash step started on "+result.current_side+". Verify both temples before retrying.");
      if(result?.images){
        const details=text(item,"details","");
        text(details,"summary","Image sizes and SHA-256");
        for(const [side,image] of Object.entries(result.images)){
          text(details,"p",side+" · "+image.bytes+" bytes · "+image.sha256);
        }
      }
      if(event.log)text(item,"code",event.log);
    }
  }

  async function poll(){
    try{
      snapshot=await request("/api/status");
      disconnected=false;
    }catch(err){
      disconnected=true;
    }
    render();
  }

  profile.addEventListener("change",updateButtons);
  controls.addEventListener("click",async event=>{
    const action=event.target.dataset.job;
    if(!action||event.target.disabled||submitting)return;
    const body={action,profile:action==="ram-return"?"ram":profile.value};
    if(action==="flash-daily"){
      body.confirm=window.prompt("This can write the Daily application to both temples. Keep both seated and power connected. Type FLASH DAILY to confirm.");
      if(body.confirm!=="FLASH DAILY")return;
    }
    submitting=true;
    error="";
    updateButtons();
    try{
      await request("/api/jobs",body);
    }catch(err){
      error=err.message;
    }finally{
      submitting=false;
      await poll();
    }
  });
  controls.hidden=false;
  poll();
  window.setInterval(poll,1250);
})();
