/* Only the display changes here. C supplies all search results and coordinates. */
'use strict';
function initMap(map) {
  const stage = document.createElement('div');
  stage.className = 'map-stage';
  map.before(stage);
  stage.append(map);
  const info = document.createElement('aside');
  info.className = 'hospital-info';
  info.hidden = true;
  info.setAttribute('aria-live', 'polite');
  const hospitalName = document.createElement('strong');
  const distance = document.createElement('span');
  const close = document.createElement('button');
  close.type = 'button';
  close.setAttribute('aria-label', 'Close hospital details');
  close.textContent = '×';
  info.append(hospitalName, distance, close);
  stage.append(info);
  let selected = null;
  function dismiss(restoreFocus = false) {
    selected?.classList.remove('selected-hospital');
    if (restoreFocus) selected?.focus({preventScroll:true});
    selected = null;
    info.hidden = true;
  }
  function positionInfo() {
    if (!selected) return;
    const pin = selected.querySelector('circle').getBoundingClientRect();
    const bounds = stage.getBoundingClientRect();
    const x = pin.left + pin.width/2 - bounds.left;
    const y = pin.top + pin.height/2 - bounds.top;
    info.hidden = x < 0 || x > bounds.width || y < 0 || y > bounds.height;
    if (info.hidden) return;
    const top = y - info.offsetHeight - 25;
    info.style.top = (top >= 6 ? top : y + 25) + 'px';
    info.style.left = Math.max(6, Math.min(x - info.offsetWidth/2, bounds.width - info.offsetWidth - 6)) + 'px';
  }
  function inspect(pin) {
    dismiss();
    selected = pin;
    pin.classList.add('selected-hospital');
    hospitalName.textContent = pin.dataset.hospital;
    distance.textContent = pin.dataset.distance + ' from your location';
    positionInfo();
  }
  close.addEventListener('click', () => dismiss(true));
  stage.addEventListener('keydown', e => {
    if (e.key === 'Escape') dismiss(true);
    const pin = e.target.closest('[data-hospital]');
    if (pin && (e.key === 'Enter' || e.key === ' ')) {
      e.preventDefault();
      inspect(pin);
    }
  });
  const {width, height} = map.viewBox.baseVal;
  let view = {x: 0, y: 0, width, height};
  let frame = 0;
  function svg(tag, cls, parent) {
    const el = document.createElementNS(map.namespaceURI, tag);
    el.setAttribute('class', cls);
    parent.append(el);
    return el;
  }
  const leaders = svg('g', 'label-lines', map);
  map.insertBefore(leaders, map.querySelector('.pins'));
  const layer = svg('g', 'label-overlay', map);
  const labels = [];
  // Use the result order emitted by C. Place neighborhoods last.
  for (const selector of ['.you-lbl', '.service-label', '.district']) {
    map.querySelectorAll(selector).forEach(text => {
      const district = selector === '.district';
      const group = svg('g', district ? 'area-name' : 'service-name', layer);
      const line = district ? null : svg('line', 'label-leader', leaders);
      const box = svg('rect', 'label-backdrop', group);
      const x = Number(text.getAttribute('x')), y = Number(text.getAttribute('y'));
      box.setAttribute('rx', 5);
      group.append(text);
      text.setAttribute('x', 0);
      text.setAttribute('y', 0);
      labels.push({text, name: text.textContent, group, line, box, x, y, district});
    });
  }
  const markers = Array.from(map.querySelectorAll('.pin, .hit, .you'), group => {
    const circle = group.querySelector('circle');
    return {group, x: Number(circle.getAttribute('cx')), y: Number(circle.getAttribute('cy')),
      radius: group.matches('.you') ? 20 : Number(circle.getAttribute('r')) + 1};
  });
  const deco = map.querySelector('.deco');
  const toolbar = document.createElement('div');
  toolbar.className = 'map-zoom-controls';
  toolbar.setAttribute('role', 'group');
  toolbar.setAttribute('aria-label', 'Map zoom');
  const zoomOut = document.createElement('button'), zoomIn = document.createElement('button');
  const reset = document.createElement('button'), status = document.createElement('span');
  for (const [button, text, title] of [[zoomOut,'−','Zoom out'],[zoomIn,'+','Zoom in'],[reset,'Reset','Reset map zoom']]) {
    button.type = 'button';
    button.textContent = text;
    button.setAttribute('aria-label', title);
  }
  status.className = 'zoom-status';
  status.setAttribute('aria-live', 'polite');
  const help = document.createElement('span');
  help.className = 'map-zoom-help';
  help.textContent = 'Scroll to zoom · Drag to pan';
  toolbar.append(zoomOut, zoomIn, reset, status, help);
  stage.before(toolbar);

  // Keep the label and marker sizes stable in screen pixels while the map scales.
  // Wrap long service names at a word boundary, including on small displays.
  function measure(item, limit) {
    const {text, name, district} = item;
    if (item.limit === limit) return item.bounds;
    text.textContent = name;
    if (!district && text.getComputedTextLength() > limit) {
      text.textContent = '';
      let row = svg('tspan', '', text);
      for (const word of name.split(/\s+/)) {
        const previous = row.textContent;
        row.textContent = previous ? previous + ' ' + word : word;
        if (previous && row.getComputedTextLength() > limit) {
          row.textContent = previous;
          row = svg('tspan', '', text);
          row.setAttribute('x', 0);
          row.setAttribute('dy', 18);
          row.textContent = word;
        }
      }
    }
    item.limit = limit;
    item.bounds = text.getBBox();
    return item.bounds;
  }

  // Keep district names close to their anchors. Service names can move farther
  // away as their thin leader lines still point to the exact marker.
  function place(item, x, y, w, h, W, H, occupied) {
    const left = Math.max(6, Math.min(W-w-6, x-w/2));
    const positions = [];
    if (item.district) {
      for (const dy of [0, -18, 18, -34, 34]) positions.push([left, y-h/2+dy]);
    } else {
      for (const dy of [0, -32, 32, -60, 60, -88, 88, -116, 116]) {
        positions.push([x+24, y-h/2+dy], [x-w-24, y-h/2+dy]);
        if (dy) positions.push([left, y+dy-(dy < 0 ? h : 0)]);
      }
      for (let top = 6; top+h <= H-6; top += 12) {
        positions.push([left, top], [6, top], [W-w-6, top]);
      }
    }
    for (const [l,t] of positions) {
      if (l < 6 || t < 6 || l+w > W-6 || t+h > H-6) continue;
      if (occupied.some(r => l < r.right+4 && l+w+4 > r.left && t < r.bottom+4 && t+h+4 > r.top)) continue;
      occupied.push({left:l, top:t, right:l+w, bottom:t+h});
      return {l,t};
    }
  }

  function layout() {
    frame = 0;
    const scale = map.getScreenCTM()?.a;
    if (!scale) return;
    const W = view.width*scale, H = view.height*scale;
    const transform = `translate(${view.x} ${view.y}) scale(${1/scale})`;
    layer.setAttribute('transform', transform);
    leaders.setAttribute('transform', transform);
    const occupied = [];
    for (const marker of markers) {
      const {group, x, y, radius} = marker;
      group.setAttribute('transform', `translate(${x} ${y}) scale(${1/scale}) translate(${-x} ${-y})`);
      const cx = (x-view.x)*scale, cy = (y-view.y)*scale;
      occupied.push({left:cx-radius, top:cy-radius, right:cx+radius, bottom:cy+radius});
    }
    for (const el of deco.children) {
      const b = el.getBBox();
      occupied.push({left:(b.x-view.x)*scale, top:(b.y-view.y)*scale,
        right:(b.x+b.width-view.x)*scale, bottom:(b.y+b.height-view.y)*scale});
    }
    for (const item of labels) {
      const {text, group, line, box} = item;
      const x = (item.x-view.x)*scale, y = (item.y-view.y)*scale;
      group.style.visibility = 'hidden';
      if (line) line.style.visibility = 'hidden';
      if (x < 0 || x > W || y < 0 || y > H) continue;
      const bounds = measure(item, Math.min(220, Math.round(W*.55)));
      const w = bounds.width+12, h = bounds.height+6;
      const pos = place(item, x, y, w, h, W, H, occupied);
      if (!pos) continue; // Never force two labels into the same space.
      const {l,t} = pos;
      group.setAttribute('transform', `translate(${l} ${t})`);
      box.setAttribute('width', w);
      box.setAttribute('height', h);
      text.setAttribute('transform', `translate(${6-bounds.x} ${3-bounds.y})`);
      group.style.visibility = 'visible';
      if (line) {
        line.setAttribute('x1',x); line.setAttribute('y1',y);
        line.setAttribute('x2',Math.max(l,Math.min(l+w,x)));
        line.setAttribute('y2',Math.max(t,Math.min(t+h,y)));
        line.style.visibility = 'visible';
      }
    }
    positionInfo();
  }
  function schedule() {
    if (!frame) frame = requestAnimationFrame(layout);
  }
  function render() {
    view.x = Math.max(0, Math.min(width-view.width, view.x));
    view.y = Math.max(0, Math.min(height-view.height, view.y));
    map.setAttribute('viewBox', `${view.x} ${view.y} ${view.width} ${view.height}`);
    const zoom = width/view.width;
    map.classList.toggle('zoomed', zoom > 1);
    status.textContent = zoom.toFixed(1) + '×';
    zoomOut.disabled = zoom <= 1;
    zoomIn.disabled = zoom >= 8;
    schedule();
  }
  function zoom(factor, anchor = {x:view.x+view.width/2, y:view.y+view.height/2}) {
    const next = Math.max(width/8, Math.min(width, view.width*factor));
    const ratio = next/view.width;
    view = {x:anchor.x-(anchor.x-view.x)*ratio, y:anchor.y-(anchor.y-view.y)*ratio,
            width:next, height:height*next/width};
    render();
  }
  map.addEventListener('wheel', event => {
    if (!event.deltaY || event.ctrlKey) return;
    event.preventDefault();
    const point = new DOMPoint(event.clientX,event.clientY);
    const pixels = event.deltaY * (event.deltaMode === 1 ? 16 : event.deltaMode === 2 ? 400 : 1);
    zoom(Math.exp(Math.max(-.45, Math.min(.45, pixels*.0025))),
         point.matrixTransform(map.getScreenCTM().inverse()));
  }, {passive:false});
  zoomIn.addEventListener('click', () => zoom(.8));
  zoomOut.addEventListener('click', () => zoom(1.25));
  reset.addEventListener('click', () => { view = {x:0, y:0, width, height}; render(); });

  // Distinguish panning, hospital inspection and choosing a new origin.
  let drag, moved = false;
  map.addEventListener('dragstart', e => e.preventDefault());
  map.addEventListener('pointerdown', e => {
    moved = false;
    if (!e.isPrimary || e.button !== 0 || view.width === width) return;
    drag = {x:e.clientX, y:e.clientY, origin:view, scale:map.getScreenCTM().a, id:e.pointerId};
  });
  map.addEventListener('pointermove', e => {
    if (e.pointerId !== drag?.id || !e.buttons) return;
    const dx = e.clientX-drag.x, dy = e.clientY-drag.y;
    if (!moved && Math.hypot(dx,dy) < 4) return;
    moved = true;
    map.setPointerCapture(e.pointerId);
    map.classList.add('dragging');
    view = {...drag.origin, x:drag.origin.x-dx/drag.scale, y:drag.origin.y-dy/drag.scale};
    render();
  });
  function endDrag() {
    drag = null;
    map.classList.remove('dragging');
  }
  map.addEventListener('pointerup', endDrag);
  map.addEventListener('pointercancel', endDrag);
  map.addEventListener('click', e => {
    if (moved && e.detail) { e.preventDefault(); return; }
    const pin = e.target.closest('[data-hospital]');
    if (pin) { e.preventDefault(); inspect(pin); }
    else dismiss();
  }, true);
  new ResizeObserver(schedule).observe(map);
  document.fonts.ready.then(() => {
    for (const item of labels) item.limit = null;
    schedule();
  });
  render();
}
document.querySelectorAll('svg.map').forEach(initMap);
