// Fuente editable: <sketch>/web/index.html. Header reproducible versionado para
// que Arduino IDE no necesite Node.js durante la compilacion.
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');
const vm = require('vm');
const root = path.resolve(__dirname, '..');
let different = false;
for (const target of ['gateway', 'node']) {
  const sourcePath = path.join(root, target, 'web', 'index.html');
  const html = fs.readFileSync(sourcePath, 'utf8').replace(/\r\n/g, '\n');
  let scriptNumber = 0;
  for (const match of html.matchAll(/<script(?:\s[^>]*)?>([\s\S]*?)<\/script>/gi)) {
    new vm.Script(match[1], {filename: target + '-script-' + (++scriptNumber)});
  }
  const compressed = zlib.gzipSync(Buffer.from(html), {level: 9, mtime: 0});
  compressed[9] = 255; // Gzip OS = unknown: mismo header en Windows y Linux.
  const lines = [];
  for (let i = 0; i < compressed.length; i += 20) lines.push('  ' + [...compressed.subarray(i,i+20)].map(v=>'0x'+v.toString(16).padStart(2,'0')).join(',') + ',');
  const header = '#pragma once\n#include <Arduino.h>\n// Generado por scripts/generate-web.cjs; editar web/index.html.\nstatic const uint8_t INDEX_HTML[] PROGMEM = {\n' + lines.join('\n') + '\n};\n';
  const output = path.join(root,target,'src','web','index_html.h');
  if (process.argv.includes('--check')) {
    if (!fs.existsSync(output) || fs.readFileSync(output,'utf8').replace(/\r\n/g,'\n') !== header) { different = true; process.stderr.write(target + ': header web desactualizado\n'); }
  } else fs.writeFileSync(output, header);
  if (!zlib.gunzipSync(compressed).equals(Buffer.from(html))) throw Error('Roundtrip gzip invalido');
  process.stdout.write(target + ': HTML/JS OK; ' + Buffer.byteLength(html) + ' -> ' + compressed.length + ' bytes gzip\n');
}
if (different) process.exitCode = 1;
