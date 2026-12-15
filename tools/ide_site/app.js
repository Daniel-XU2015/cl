const src = document.getElementById('src');
const out = document.getElementById('out');
const status = document.getElementById('status');
const mode = document.getElementById('mode');

function show(s) { out.textContent = s; }
function setBusy(b) {
  document.querySelectorAll('button').forEach(x => x.disabled = b);
  status.textContent = b ? 'building...' : 'ready';
}
async function api(path, body) {
  const r = await fetch(path, {
    method: 'POST',
    headers: { 'content-type': 'application/json' },
    body: JSON.stringify(body)
  });
  const j = await r.json();
  return (j.stdout || '') + (j.stderr || '') + '\nexit=' + j.code;
}
async function build(run) {
  setBusy(true);
  show('building...');
  try {
    let text = await api('/api/build', { source: src.value, mode: mode.value });
    if (run && mode.value === 'exe') text += '\n--- run ---\n' + await api('/api/run', {});
    show(text);
  } catch (e) { show(String(e)); }
  setBusy(false);
}
document.getElementById('build').onclick = () => build(false);
document.getElementById('buildrun').onclick = () => build(true);
document.getElementById('check').onclick = async () => {
  setBusy(true);
  try { show(await api('/api/check', { source: src.value })); }
  catch (e) { show(String(e)); }
  setBusy(false);
};
