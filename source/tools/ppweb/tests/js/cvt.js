const calls = [];
__N.cv = (id, op, nums, s1, s2) => { calls.push(op); return op === 'measure' ? 77 : 0; };
__pp.load(std.loadFile('/tmp/cv.html'), 'https://t/');
os.setTimeout(() => { const s = __pp.snapshot(); PR('canvas tag:', /<canvas[^>]*>/.exec(s)[0]); PR('ops:', calls.length, calls.slice(0, 12).join(',')); }, 20);
