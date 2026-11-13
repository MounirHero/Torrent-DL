try {
  const fx = document.querySelector('ytd-watch-flexy'), d = (fx && fx.__data) || {};
  const wms = Array.from(document.querySelectorAll('ytd-watch-metadata'));
  console.log('flexy: watchMetadataRefresh=' + d.watchMetadataRefresh + ' | videoPrimaryInfoRenderer ' + typeof d.videoPrimaryInfoRenderer + ' | videoSecondaryInfoRenderer ' + typeof d.videoSecondaryInfoRenderer + ' | data ' + typeof d.data + (d.data ? ' keys ' + Object.keys(d.data).slice(0, 8).join(',') : ''));
  wms.forEach((w, i) => console.log('watch-metadata ' + i + ': attrs ' + Array.from(w.attributes).map((a) => a.name + '=' + String(a.value).slice(0, 30)).join(' ') + ' | upgraded __data ' + !!w.__data + ' | primary ' + typeof (w.__data || {}).videoPrimaryInfoRenderer));
} catch (e) { console.log('diag error ' + e + ' ' + (e.stack || '').slice(0, 200)); }
