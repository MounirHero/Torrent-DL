import * as THREE from './three.module.js';
import { build } from './scene.mjs';
import * as std from 'qjs:std';
const W = 800, H = 450;
const canvas = { width: W, height: H, style: {}, _a: { width: String(W), height: String(H) }, getAttribute(n) { return this._a[n]; }, setAttribute(n, v) { this._a[n] = String(v); if (n === 'width') this.width = +v; if (n === 'height') this.height = +v; },
  addEventListener() {}, removeEventListener() {}, getContext() { return null; }, clientWidth: W, clientHeight: H };
const gl = globalThis.__ppMakeWebGL2(canvas, { antialias: false });
if (!gl) throw new Error('no WebGL 2 context');
print('context:', gl.getParameter(gl.VERSION), '|', gl.getParameter(gl.SHADING_LANGUAGE_VERSION), '| renderer', gl.getParameter(gl.RENDERER));
const renderer = new THREE.WebGLRenderer({ canvas, context: gl, antialias: false });
const { scene, camera } = build(THREE, renderer, W, H);
const t0 = performance.now(); renderer.render(scene, camera); const t1 = performance.now();
let frames = 20; const t2 = performance.now(); for (let i = 0; i < frames; i++) { scene.children[scene.children.length - 1].position.x = Math.sin(i * 0.2) * 5; renderer.render(scene, camera); } gl.finish(); const t3 = performance.now();
print(`first frame (shader compiles) ${(t1 - t0).toFixed(0)} ms; then ${((t3 - t2) / frames).toFixed(1)} ms per frame; draw calls ${renderer.info.render.calls}, triangles ${renderer.info.render.triangles}, programs ${renderer.info.programs.length}`);
scene.children[scene.children.length - 1].position.x = 0; renderer.render(scene, camera);
const px = new Uint8Array(W * H * 4); gl.readPixels(0, 0, W, H, gl.RGBA, gl.UNSIGNED_BYTE, px);
const f = std.open('/tmp/gl2/ours.rgba', 'wb'); f.write(px.buffer, 0, px.length); f.close();
print('gl errors:', gl.getError());
