import React, { useState, useEffect } from 'react';
import { createRoot } from 'react-dom/client';
function App() {
  const [q, setQ] = useState('');
  const [items, setItems] = useState([]);
  const [page, setPage] = useState('home');
  useEffect(() => { fetch('/api/list').then(r => r.json()).then(j => setItems(j.items)); }, []);
  useEffect(() => { const f = () => setPage(location.pathname === '/' ? 'home' : 'about'); window.addEventListener('popstate', f); return () => window.removeEventListener('popstate', f); }, []);
  const go = (e, p) => { e.preventDefault(); history.pushState({}, '', p === 'home' ? '/' : '/about'); setPage(p); };
  const shown = items.filter(i => i.toLowerCase().includes(q.toLowerCase()));
  return (
    <div className="app">
      <nav><a href="/" onClick={e => go(e, 'home')}>Home</a> <a id="about" href="/about" onClick={e => go(e, 'about')}>About</a></nav>
      {page === 'home' ? (
        <main>
          <h1>React {React.version} on ppweb</h1>
          <input id="filter" placeholder="Filter" value={q} onChange={e => setQ(e.target.value)} />
          <p id="count">{shown.length} of {items.length}</p>
          <ul>{shown.map(i => <li key={i} className="row">{i}</li>)}</ul>
          <Counter />
        </main>
      ) : <main><h1 id="abouth">About page</h1></main>}
    </div>);
}
function Counter() { const [n, setN] = useState(0); return <button id="inc" onClick={() => setN(n + 1)}>Clicked {n} times</button>; }
createRoot(document.getElementById('root')).render(<App />);
