import { set, get, keys } from 'idb-keyval';
import Dexie from 'dexie';
(async () => {
  const out = [];
  try {
    await set('hello', { msg: 'world', n: 42 });
    const v = await get('hello'); out.push('idb-keyval get: ' + JSON.stringify(v) + ' keys: ' + (await keys()).join(','));
    const db = new Dexie('games');
    db.version(1).stores({ games: '++id, title, platform, year' });
    await db.games.bulkAdd([{ title: 'Astro Bot', platform: 'PS5', year: 2024 }, { title: 'Bloodborne', platform: 'PS4', year: 2015 }, { title: 'Returnal', platform: 'PS5', year: 2021 }]);
    const ps5 = await db.games.where('platform').equals('PS5').sortBy('year');
    out.push('Dexie PS5 by year: ' + ps5.map(g => g.title + ' ' + g.year).join(', '));
    const n = await db.games.where('year').above(2016).count(); out.push('after 2016: ' + n);
    await db.games.where('title').startsWith('Blood').modify({ year: 2016 });
    out.push('modified: ' + (await db.games.get({ title: 'Bloodborne' })).year);
  } catch (e) { out.push('ERROR ' + e + ' ' + (e && e.inner ? e.inner.stack : e.stack)); }
  document.getElementById('o').textContent = out.join(' || ');
})();
