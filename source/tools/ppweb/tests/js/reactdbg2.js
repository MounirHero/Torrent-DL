__N.load = (u) => (u.endsWith('app.js') ? std.loadFile('/tmp/reacttest/app.js') : null);
__pp.load('<html><body><div id="root"></div><script src="/app.js"></script></body></html>', 'https://r.test/');
os.setTimeout(() => {
  const inp = document.getElementById('filter');
  const pk = Object.keys(inp).find(k => k.startsWith('__reactProps'));
  const tr = inp._valueTracker;
  PR('props key', pk, 'tracker', !!tr, tr && JSON.stringify(tr.getValue()), 'ctor proto has value:', !!Object.getOwnPropertyDescriptor(inp.constructor.prototype, 'value'));
  __pp.snapshot(); __pp.click(inp.__ppid);
  __pp.type('an', false);
  PR('after type: node.value', JSON.stringify(inp.value), 'tracker', tr && JSON.stringify(tr.getValue()));
  os.setTimeout(() => { PR('count now:', document.getElementById('count').textContent, 'value', inp.value);
    inp[pk].onChange({ target: inp, currentTarget: inp });
    os.setTimeout(() => PR('after manual onChange:', document.getElementById('count').textContent), 30); }, 30);
}, 30);
