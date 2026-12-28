"use strict";

const image = document.getElementById("frame");
const interaction = image.parentElement;
const keyboard = document.getElementById("keyboard");
const placeholder = document.getElementById("empty");
const feed = new CastFeed(image,placeholder,placeholder.lastElementChild,true);
const bridge = window.chrome?.webview;
const allowedKeys = new Set(["Backspace","Delete","Enter","ArrowLeft","ArrowRight","ArrowUp","ArrowDown","Home","End","Tab"]);
let timer, cast, metadata, drag, composing = false, lastWheel = 0;

function canControl() {
  return bridge && cast?.control && cast?.viewport && feed.readyFor(cast);
}
function send(command) {
  if (!canControl()) return;
  bridge.postMessage({ kind:"input", command:{...command,generation:cast.generation,viewport:cast.viewport,controlEpoch:cast.controlEpoch} });
}

async function readCast() {
  try {
    const response = await fetch("/api/cast/state", {cache:"no-store", signal:AbortSignal.timeout(2500)});
    if (!response.ok) throw new Error("cast_state_unavailable");
    const next = await response.json();
    if (!next.control || next.generation !== cast?.generation || next.viewport !== cast?.viewport
        || next.controlEpoch !== cast?.controlEpoch) {
      drag = null;
      keyboard.value = "";
    }
    cast = next;
    feed.update(cast);
    for(const surface of [image,feed.canvas])surface.toggleAttribute("data-control",!!(bridge && cast.control));
    const status = [cast.width,cast.height,cast.control].join(":");
    if (status !== metadata) {
      metadata = status;
      bridge?.postMessage({width:cast.width,height:cast.height,control:cast.control});
    }
  } catch {
    cast = null;
    drag = null;
    metadata = null;
    keyboard.value = "";
    image.removeAttribute("data-control");
    feed.canvas.removeAttribute("data-control");
    bridge?.postMessage({width:0,height:0,control:false});
    feed.reset("接收端离线");
  } finally {
    if (timer !== null) timer = setTimeout(readCast,cast?.active ? 250 : 550);
  }
}

const clamp = value => Math.min(1,Math.max(0,value));
function screenPoint(event, allowOutside = false) {
  const rect = feed.surface().getBoundingClientRect();
  const scale = Math.min(rect.width / cast.width,rect.height / cast.height);
  const width = cast.width * scale, height = cast.height * scale;
  const x = (event.clientX - rect.left - (rect.width - width) / 2) / width;
  const y = (event.clientY - rect.top - (rect.height - height) / 2) / height;
  if (!allowOutside && (x < 0 || y < 0 || x > 1 || y > 1)) return null;
  return [clamp(x),clamp(y)];
}

interaction.addEventListener("pointerdown",event => {
  if (event.target!==feed.surface() || !event.isTrusted || event.button !== 0 || !event.isPrimary || !canControl()) return;
  const point = screenPoint(event);
  if (!point) return;
  event.preventDefault();
  interaction.setPointerCapture(event.pointerId);
  drag = { id:event.pointerId, started:performance.now(), last:0, moved:false, points:[point] };
});
interaction.addEventListener("pointermove",event => {
  if (!drag || drag.id !== event.pointerId || !canControl()) return;
  const now = performance.now();
  const point = screenPoint(event,true);
  const start = drag.points[0];
  drag.moved ||= Math.hypot((point[0] - start[0]) * cast.width,(point[1] - start[1]) * cast.height) > 5;
  if (now - drag.last < 16 || drag.points.length >= 31) return;
  drag.last = now;
  drag.points.push(point);
});
interaction.addEventListener("pointerup",event => {
  if (!drag || drag.id !== event.pointerId) return;
  const trace = drag;
  drag = null;
  if (!event.isTrusted || !canControl()) return;
  const end = screenPoint(event,true);
  const elapsed = performance.now() - trace.started;
  const moved = trace.moved || Math.hypot((end[0] - trace.points[0][0]) * cast.width,(end[1] - trace.points[0][1]) * cast.height) > 5;
  send({kind:"pointer",points:moved ? [...trace.points,end] : [trace.points[0]],
    duration:moved ? Math.round(Math.min(420,Math.max(70,elapsed))) : elapsed >= 550 ? 600 : 50});
  keyboard.focus({preventScroll:true});
});
for (const type of ["pointercancel","lostpointercapture"]) interaction.addEventListener(type,() => { drag = null; });
interaction.addEventListener("wheel",event => {
  if (event.target!==feed.surface() || !event.isTrusted || !canControl() || event.ctrlKey) return;
  const point = screenPoint(event);
  if (!point) return;
  event.preventDefault();
  const now = performance.now();
  const vertical = Math.abs(event.deltaY) >= Math.abs(event.deltaX);
  const delta = vertical ? event.deltaY : event.deltaX;
  if (!delta || now - lastWheel < 120) return;
  lastWheel = now;
  const axis = vertical ? 1 : 0;
  const middle = Math.min(.78,Math.max(.22,point[axis]));
  const offset = Math.sign(delta) * Math.min(.2, Math.max(.07,Math.abs(delta) * .001));
  const start = [...point], end = [...point];
  start[axis] = middle + offset;
  end[axis] = middle - offset;
  send({kind:"pointer",points:[start,end],duration:175});
},{passive:false});

function commitText() {
  if (composing || !keyboard.value) return;
  const text = keyboard.value;
  keyboard.value = "";
  send({kind:"text",text});
}
keyboard.addEventListener("compositionstart",() => { composing = true; });
keyboard.addEventListener("compositionend",() => {
  composing = false;
  queueMicrotask(commitText);
});
keyboard.addEventListener("input",event => { if (!event.isComposing) commitText(); });
keyboard.addEventListener("keydown",event => {
  if (event.isComposing || event.keyCode === 229 || composing || event.ctrlKey || event.altKey || event.metaKey
    || !canControl() || !allowedKeys.has(event.key)) return;
  event.preventDefault();
  send({kind:"key",key:event.key});
});
window.addEventListener("blur",() => { drag = null; keyboard.value = ""; composing = false; });
window.addEventListener("pagehide",() => {
  clearTimeout(timer);
  timer = null;
  feed.reset();
});
void readCast();
