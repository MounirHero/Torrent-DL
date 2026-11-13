const vueSrc = std.loadFile('/tmp/reacttest/node_modules/vue/dist/vue.global.prod.js');
__N.load = (u) => (u.endsWith('vue.js') ? vueSrc : u.endsWith('app.js') ? `
  const { createApp, ref, computed } = Vue;
  createApp({ setup() { const q = ref(''); const items = ref(['Mario', 'Zelda', 'Halo', 'Gears']); const n = ref(0);
    const shown = computed(() => items.value.filter(i => i.toLowerCase().includes(q.value.toLowerCase())));
    return { q, shown, n }; },
    template: '<div><input id="f" v-model="q" placeholder="Filter"><p id="c">{{ shown.length }} games</p><ul><li v-for="i in shown" :key="i">{{ i }}</li></ul><button id="b" @click="n++">Vue clicks: {{ n }}</button></div>' }).mount('#app');` : null);
__pp.load('<html><body><div id="app"></div><script src="/vue.js"></script><script src="/app.js"></script></body></html>', 'https://v.test/');
os.setTimeout(() => {
  __pp.snapshot();
  PR('mounted:', document.getElementById('c') ? document.getElementById('c').textContent : 'NO');
  __pp.click(document.getElementById('b').__ppid);
  __pp.click(document.getElementById('f').__ppid); __pp.type('ze', false);
  os.setTimeout(() => PR('after click + typing "ze":', document.getElementById('c').textContent, '|', document.getElementById('b').textContent), 30);
}, 30);
