import * as os from 'qjs:os';
import * as std from 'qjs:std';
globalThis.setTimeout = (f, ms) => os.setTimeout(f, ms); globalThis.clearTimeout = (t) => os.clearTimeout(t);
let iv = []; globalThis.setInterval = (f, ms) => { const h = { on: true }; const loop = () => { if (!h.on) return; f(); os.setTimeout(loop, ms); }; os.setTimeout(loop, ms); return h; }; globalThis.clearInterval = (h) => { if (h) h.on = false; };
globalThis.Event = class { constructor(t) { this.type = t; } }; globalThis.dispatchEvent = () => true;
const THREE = await import('./three.module.js');
const f = std.open('/tmp/gl2/tone.mp3', 'rb'); f.seek(0, std.SEEK_END); const n = f.tell(); f.seek(0, std.SEEK_SET); const ab = new ArrayBuffer(n); f.read(ab, 0, n); f.close();
const listener = new THREE.AudioListener(); const cam = new THREE.PerspectiveCamera(); cam.add(listener); cam.updateMatrixWorld(true); listener.updateMatrixWorld(true);
const buf = await listener.context.decodeAudioData(ab);
const d = buf.getChannelData(0); let peak = 0; for (let i = 0; i < d.length; i++) peak = Math.max(peak, Math.abs(d[i]));
print(`decoded mp3: ${buf.duration.toFixed(3)} s, ${buf.numberOfChannels} ch, ${buf.sampleRate} Hz, peak ${peak.toFixed(2)} (a real 440 Hz tone, not silence)`);
// 1) a non-positional sound panned hard left with StereoPanner
const ctx = listener.context, src = ctx.createBufferSource(), pan = ctx.createStereoPanner(), g = ctx.createGain();
src.buffer = buf; pan.pan.value = -1; g.gain.value = 0.5; src.connect(pan); pan.connect(g); g.connect(ctx.destination);
let ended = false; src.onended = () => { ended = true; };
src.start();
const a = __N.mixTest(4800); print(`panned left, gain 0.5: rms L ${a[0].toFixed(3)}  R ${a[1].toFixed(3)}`);
__N.mixTest(48000 - 4800);   // the rest of the second
await new Promise(r => setTimeout(r, 120));
print('onended after the clip:', ended);
// 2) three.js PositionalAudio: near vs far, right side of the listener
const s3 = new THREE.PositionalAudio(listener); s3.setBuffer(buf); s3.setRefDistance(1); s3.setRolloffFactor(1);
const obj = new THREE.Object3D(); obj.add(s3); obj.position.set(2, 0, 0); obj.updateMatrixWorld(true);
s3.play(); obj.updateMatrixWorld(true); await new Promise(r => setTimeout(r, 60));
const near = __N.mixTest(4800);
s3.stop(); __N.mixTest(4800);
obj.position.set(20, 0, 0); s3.play(); obj.updateMatrixWorld(true); await new Promise(r => setTimeout(r, 60));
const far = __N.mixTest(4800); s3.stop();
print(`positional, 2 m to the right: L ${near[0].toFixed(3)} R ${near[1].toFixed(3)} | 20 m: L ${far[0].toFixed(3)} R ${far[1].toFixed(3)}`);
