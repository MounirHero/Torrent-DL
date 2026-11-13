// the same scene for both engines: PBR materials, a shadow-casting light, 300 enemies, a data texture, ACES + sRGB
export function build(THREE, renderer, w, h) {
  renderer.setSize(w, h, false);
  renderer.shadowMap.enabled = true; renderer.shadowMap.type = THREE.PCFShadowMap;
  renderer.toneMapping = THREE.ACESFilmicToneMapping; renderer.outputColorSpace = THREE.SRGBColorSpace;
  const scene = new THREE.Scene(); scene.background = new THREE.Color(0x7fb2e5);
  const camera = new THREE.PerspectiveCamera(55, w / h, 0.1, 300); camera.position.set(0, 22, 30); camera.lookAt(0, 0, 0);
  scene.add(new THREE.AmbientLight(0xffffff, 0.6));
  const sun = new THREE.DirectionalLight(0xffffff, 2.2); sun.position.set(15, 30, 10); sun.castShadow = true;
  sun.shadow.mapSize.set(1024, 1024); Object.assign(sun.shadow.camera, { left: -40, right: 40, top: 40, bottom: -40 }); scene.add(sun);
  const N = 64, px = new Uint8Array(N * N * 4);
  for (let y = 0; y < N; y++) for (let x = 0; x < N; x++) { const o = (y * N + x) * 4, c = ((x >> 3) + (y >> 3)) & 1; px[o] = c ? 90 : 60; px[o + 1] = c ? 170 : 130; px[o + 2] = c ? 80 : 60; px[o + 3] = 255; }
  const tex = new THREE.DataTexture(px, N, N); tex.wrapS = tex.wrapT = THREE.RepeatWrapping; tex.repeat.set(8, 8); tex.colorSpace = THREE.SRGBColorSpace; tex.needsUpdate = true;
  const ground = new THREE.Mesh(new THREE.PlaneGeometry(80, 80), new THREE.MeshStandardMaterial({ map: tex, roughness: 0.9 }));
  ground.rotation.x = -Math.PI / 2; ground.receiveShadow = true; scene.add(ground);
  const geo = new THREE.BoxGeometry(1, 1, 1), cols = [0xe53935, 0xfdd835, 0x1e88e5, 0x8e24aa];
  const mats = cols.map(c => new THREE.MeshStandardMaterial({ color: c, roughness: 0.5, metalness: 0.1 }));
  let seed = 7; const rnd = () => (seed = (seed * 16807) % 2147483647) / 2147483647;
  for (let i = 0; i < 300; i++) { const m = new THREE.Mesh(geo, mats[i % 4]); m.position.set((rnd() - 0.5) * 60, 0.5, (rnd() - 0.5) * 40); m.rotation.y = rnd() * 6.28; m.castShadow = true; scene.add(m); }
  const ball = new THREE.Mesh(new THREE.SphereGeometry(3, 48, 24), new THREE.MeshStandardMaterial({ color: 0xffffff, metalness: 0.9, roughness: 0.25 }));
  ball.position.set(0, 3, 0); ball.castShadow = true; scene.add(ball);
  return { scene, camera };
}
