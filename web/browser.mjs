// Static hosting adapter. The same C request handlers generate the interface
// here and on localhost. Form data and search coordinates stay in the browser.
import createEngine from './resq.mjs';

async function start() {
  const engine = await createEngine();
  const file = '/services.csv';
  const key = 'resq:services:v1';
  let persistent = true;
  try {
    const csv = localStorage.getItem(key);
    if (csv) engine.FS.writeFile(file, csv);
  } catch { persistent = false; }

  function show(url, body = null) {
    const response = engine.ccall('resq_page', 'string',
      ['number', 'string', 'string', 'string'],
      [Number(body !== null), url.pathname, url.search.slice(1), body ?? '']);
    if (response.startsWith('/')) {
      if (url.pathname === '/add') {
        try { localStorage.setItem(key, engine.FS.readFile(file, {encoding:'utf8'})); }
        catch { persistent = false; }
      }
      navigate(new URL(response, location.origin));
      return;
    }
    const page = new DOMParser().parseFromString(response, 'text/html');
    document.title = page.title;
    document.body.replaceChildren(...page.body.childNodes);
    const add = document.querySelector('.add form');
    if (add) {
      const note = document.createElement('p');
      note.className = 'hint';
      note.textContent = 'Added services are saved only in this browser.';
      add.prepend(note);
    }
    if (!persistent) {
      const warning = document.createElement('p');
      warning.className = 'note bad';
      warning.textContent = 'Browser storage is unavailable. Changes last until you reload.';
      document.querySelector('main').prepend(warning);
    }
    document.querySelectorAll('svg.map').forEach(initMap);
  }

  function navigate(url) {
    // Use fragments so refresh and back work on plain static hosting.
    history.pushState(null, '', '/#' + url.pathname + url.search);
    show(url);
  }
  function restore() {
    const path = location.hash.slice(1) || location.pathname + location.search;
    show(new URL(path, location.origin));
  }
  document.addEventListener('click', event => {
    const link = event.target.closest('a[href]');
    if (!link || event.defaultPrevented || event.button !== 0 ||
        event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return;
    const url = new URL(link.getAttribute('href'), location.origin);
    if (url.origin !== location.origin) return;
    event.preventDefault();
    navigate(url);
    if (link.closest('nav, .tools, .brand')) window.scrollTo(0,0);
  });
  document.addEventListener('submit', event => {
    event.preventDefault();
    const form = event.target;
    const url = new URL(form.action);
    const data = new URLSearchParams(new FormData(form)).toString();
    if (form.method === 'post') show(url, data);
    else {
      url.search = data;
      navigate(url);
    }
  });
  window.addEventListener('popstate', restore);
  restore();
}

start().catch(error => {
  console.error(error);
  document.querySelector('main').textContent =
    'ResQ could not start. Reload this page in a browser with WebAssembly enabled.';
});
