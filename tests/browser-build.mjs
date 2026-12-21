// After build-web.ps1, exercise the compiled C browser adapter in isolation.
import assert from 'node:assert/strict';
import createEngine from '../dist/resq.mjs';
const engine = await createEngine();
function render(path, query = '', body = null) {
  return engine.ccall('resq_page', 'string', ['number','string','string','string'],
    [Number(body !== null),path,query,body ?? '']);
}
const nearest = render('/', 'type=hospital&k=1');
assert.match(nearest, /data-hospital="Kengeri Govt. Hospital" data-distance="1.97 km"/);
assert.match(nearest, /class="hit t0" role="button"/);
assert.doesNotMatch(nearest, /<a [^>]*><g class="(?:pin|hit) t0"/);
const other = render('/', 'type=police&lat=12.9634&lon=77.5740');
assert.match(other, /data-hospital="Victoria Hospital" data-distance="0.00 km"/);
assert.match(render('/tree', 'levels=6'), /Level 6/);
assert.match(render('/speed'), /Queries where answers differ<\/dt><dd>0<\/dd>/);
const redirect = render('/add', '', 'sname=Test+Hospital&stype=hospital&slat=12.9237&slon=77.4989');
assert.match(redirect, /notice=added.*saved=1/);
assert.match(engine.FS.readFile('/services.csv', {encoding:'utf8'}), /Test Hospital/);
assert.match(render('/', 'mode=radius&r=1'), /data-hospital="Test Hospital" data-distance="0.00 km"/);
assert.match(render('/rebuild', '', 'levels=4'), /notice=rebuilt/);
console.log('WebAssembly searches, markers, tree, benchmark, CSV insertion and rebuild passed.');
