# PS Play Native GL v9.47

## Browser
- Fixed: opening GitHub (and other pages with many icons) could leave the start page on screen with "Done" in the
  status bar - the engine stopped on an internal check while the page was being redrawn.
- Custom elements (class ... extends HTMLElement, customElements.define): GitHub and many modern sites build their
  menus, buttons and widgets with them; they now start and update.
- Fixed: page code that runs after a promise or await (fetch(...).then(...), async functions) could fail when it
  created elements.
- From v9.46: shadows, hidden states, <details> menus. v9.45: CSS Grid, gaps, calc().
