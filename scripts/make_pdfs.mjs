// Renders the study documents to PDF: marked turns Markdown into HTML, Mermaid draws the
// diagrams as GitHub does, and headless Chrome prints. Needs Node 22+, Chrome and internet.
//   node scripts/make_pdfs.mjs            all documents
//   node scripts/make_pdfs.mjs M3         only documents whose output path contains "M3"
import { spawn } from 'node:child_process';
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { basename, dirname, join } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const ROOT = join(dirname(fileURLToPath(import.meta.url)), '..');
const CHROME = process.env.CHROME ?? '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';

const prerequisite = (n, title) => ({
  input: `docs/sources/prerequisites/M${n}.md`, output: `docs/prerequisites/M${n}.pdf`, title: `Before Milestone ${n}`, subtitle: title,
});
const DOCUMENTS = [
  { input: 'docs/EXPLANATION.md', output: 'EXPLANATION.pdf', title: 'Market Replay Engine: Learning Notes', subtitle: 'Milestones 0 to 9, and the playground' },
  { input: 'docs/INTERVIEW_PREP.md', output: 'INTERVIEW_PREP.pdf', title: 'Interview Prep', subtitle: 'Milestones 0 to 9, and the playground' },
  prerequisite(0, 'C++ and its tools, from zero'),
  prerequisite(1, 'ITCH, bytes and fast parsing, from zero'),
  prerequisite(2, 'Markets and order books, from zero'),
  prerequisite(3, 'Making C++ fast, and proving it, from zero'),
  prerequisite(4, 'Simulating a market honestly, from zero'),
  prerequisite(5, 'Python on top of C++, and judging a strategy, from zero'),
  prerequisite(6, 'Market making, from zero'),
  prerequisite(7, 'Predicting prices without fooling yourself, from zero'),
  prerequisite(8, 'Language models with tools, for a Spring developer, from zero'),
  prerequisite(9, 'Making others believe your numbers, from zero'),
];

const STYLE = `
  @page { size: A4; }
  body { font: 10.5pt/1.55 -apple-system, "Segoe UI", Helvetica, Arial, sans-serif; color: #1f2328; margin: 0; }
  h1, h2, h3 { line-height: 1.25; margin: 1.3em 0 .5em; break-after: avoid; }
  h1 { font-size: 21pt; border-bottom: 2px solid #3b5bdb; padding-bottom: 6px; color: #1b2a6b; }
  h1.chapter { break-before: page; margin-top: 0; }
  h2 { font-size: 14.5pt; border-bottom: 1px solid #d0d7de; padding-bottom: 3px; }
  h3 { font-size: 12pt; }
  p, li { orphans: 3; widows: 3; }
  a { color: #3b5bdb; text-decoration: none; }
  code { font: 8.6pt/1.4 ui-monospace, Menlo, monospace; background: #f1f3f7; padding: 1px 4px; border-radius: 3px; }
  pre { background: #f6f8fa; border: 1px solid #e1e5ea; border-radius: 6px; padding: 8px 10px; break-inside: avoid; }
  pre code { background: none; padding: 0; font-size: 7.4pt; line-height: 1.4; white-space: pre-wrap; }
  table { border-collapse: collapse; margin: .6em 0 1em; font-size: 9.2pt; width: 100%; }
  tr { break-inside: avoid; }
  th, td { border: 1px solid #d0d7de; padding: 4px 7px; vertical-align: top; text-align: left; }
  th { background: #eef1f8; }
  blockquote { margin: .8em 0; padding: .3em 1em; border-left: 4px solid #3b5bdb; background: #f4f6fd; }
  hr { display: none; }
  img { max-width: 100%; }
  .diagram { text-align: center; margin: .8em 0 1.1em; break-inside: avoid; }
  .diagram svg { max-width: 100% !important; max-height: 115mm; height: auto; }
  details { margin: .4em 0 1em; padding: .4em .9em .2em; border-left: 4px solid #3b5bdb; background: #f6f8fe; }
  summary { list-style: none; font-weight: 700; color: #1b2a6b; break-after: avoid; }
  p:has(+ details) { break-after: avoid; }
  .cover { height: 240mm; display: flex; flex-direction: column; justify-content: center; text-align: center; break-after: page; }
  .cover h1 { border: 0; font-size: 28pt; margin: 0; }
  .cover p { color: #57606a; font-size: 12pt; margin: 4px 0; }
  .cover .bar { width: 120px; height: 6px; margin: 22px auto; border-radius: 3px; background: #3b5bdb; }
  .toc { break-after: page; } .toc li { margin: 3px 0; } .toc ul { list-style: none; padding-left: 1.2em; font-size: 9.5pt; }
`;

// Runs inside the page.
async function render(markdown) {
  const doc = document.getElementById('doc');
  doc.innerHTML = marked.parse(markdown);
  // Paper has no dropdowns, so print every answer opened.
  for (const d of doc.querySelectorAll('details')) d.open = true;
  // Relative links lead nowhere from a PDF; keep their text.
  for (const a of doc.querySelectorAll('a[href]')) {
    if (!/^(https?:|#)/.test(a.getAttribute('href'))) a.replaceWith(...a.childNodes);
  }
  const headings = [...doc.querySelectorAll('h1, h2')];
  headings.forEach((h, i) => { h.id = 'h' + i; });
  // The first two stay together: a short introduction doesn't need its own page.
  headings.filter((h) => h.tagName === 'H1').slice(2).forEach((h) => h.classList.add('chapter'));
  const toc = document.getElementById('toc');
  toc.innerHTML = '<h1>Contents</h1>';
  let list;
  for (const h of headings) {
    const link = document.createElement('a');
    link.href = '#' + h.id;
    link.textContent = h.textContent;
    if (h.tagName === 'H1') {
      const line = document.createElement('div');
      line.style.cssText = 'font-weight:700;margin-top:8px';
      line.append(link);
      list = document.createElement('ul');
      list.style.margin = '2px 0';
      toc.append(line, list);
    } else {
      const item = document.createElement('li');
      item.append(link);
      list.append(item);
    }
  }
  mermaid.initialize({ startOnLoad: false, securityLevel: 'strict' });
  let n = 0;
  for (const code of [...doc.querySelectorAll('code.language-mermaid')]) {
    const box = document.createElement('div');
    box.className = 'diagram';
    box.innerHTML = (await mermaid.render('diagram' + n++, code.textContent)).svg;
    code.parentElement.replaceWith(box);
  }
  await Promise.all([...doc.querySelectorAll('img')].map((image) => image.decode()));
  return n;
}

const escape = (s) => s.replace(/&/g, '&amp;').replace(/</g, '&lt;');
const work = mkdtempSync(join(tmpdir(), 'lobsim-pdf-'));
// Port 0 lets Chrome pick a free one; it prints the address on stderr.
const chrome = spawn(CHROME, ['--headless=new', '--remote-debugging-port=0', `--user-data-dir=${join(work, 'profile')}`, 'about:blank'],
  { stdio: ['ignore', 'ignore', 'pipe'] });
const chromeExit = new Promise((resolve) => { chrome.on('exit', resolve); });

try {
  const browserUrl = await new Promise((resolve, reject) => {
    let log = '';
    chrome.on('error', reject);
    chrome.on('exit', () => reject(new Error('Chrome stopped early:\n' + log)));
    chrome.stderr.on('data', (chunk) => {
      log += chunk;
      const match = log.match(/DevTools listening on (ws:\S+)/);
      if (match) resolve(match[1]);
    });
  });
  const socket = new WebSocket(browserUrl);
  await new Promise((resolve, reject) => { socket.onopen = resolve; socket.onerror = reject; });
  let nextId = 0;
  const waiting = new Map();
  const listeners = new Set();
  socket.onmessage = ({ data }) => {
    const message = JSON.parse(data);
    if (message.id) {
      const { resolve, reject } = waiting.get(message.id);
      waiting.delete(message.id);
      if (message.error) reject(new Error(message.error.message)); else resolve(message.result);
    } else {
      for (const listener of listeners) listener(message);
    }
  };
  const send = (method, params = {}, sessionId = undefined) => new Promise((resolve, reject) => {
    waiting.set(++nextId, { resolve, reject });
    socket.send(JSON.stringify({ id: nextId, method, params, sessionId }));
  });

  const makePdf = async ({ input, output, title, subtitle }) => {
    const page = join(work, output.replaceAll('/', '_') + '.html');
    writeFileSync(page, `<!doctype html><meta charset="utf-8"><title>${escape(title)}</title><style>${STYLE}</style>
      <script src="https://cdn.jsdelivr.net/npm/marked@12.0.2/marked.min.js"></script>
      <script src="https://cdn.jsdelivr.net/npm/mermaid@10.9.1/dist/mermaid.min.js"></script>
      <div class="cover"><h1>${escape(title)}</h1><div class="bar"></div><p>${escape(subtitle)}</p>
        <p style="font-size:10pt;margin-top:24px">From ${basename(input)}</p></div><div class="toc" id="toc"></div>
      <main id="doc"></main>`);
    const { targetId } = await send('Target.createTarget', { url: 'about:blank' });
    const { sessionId } = await send('Target.attachToTarget', { targetId, flatten: true });
    await send('Page.enable', {}, sessionId);
    const loaded = new Promise((resolve) => {
      const listener = (m) => {
        if (m.sessionId === sessionId && m.method === 'Page.loadEventFired') { listeners.delete(listener); resolve(); }
      };
      listeners.add(listener);
    });
    await send('Page.navigate', { url: pathToFileURL(page).href }, sessionId);
    await loaded;
    // The page lives in a temporary folder, so images need full addresses.
    const images = pathToFileURL(join(ROOT, dirname(input), 'images')).href;
    const markdown = readFileSync(join(ROOT, input), 'utf8').replaceAll('](images/', `](${images}/`);
    const result = await send('Runtime.evaluate',
      { expression: `(${render})(${JSON.stringify(markdown)})`, awaitPromise: true, returnByValue: true }, sessionId);
    if (result.exceptionDetails) {
      throw new Error(`${input}: ${result.exceptionDetails.exception?.description ?? result.exceptionDetails.text}`);
    }
    const { data } = await send('Page.printToPDF', {
      printBackground: true, preferCSSPageSize: true, displayHeaderFooter: true, headerTemplate: '<span></span>',
      footerTemplate: `<div style="font:7pt Helvetica;color:#57606a;width:100%;padding:0 14mm;display:flex;justify-content:space-between">
        <span>${escape(title)}</span><span><span class="pageNumber"></span> / <span class="totalPages"></span></span></div>`,
      marginTop: 0.6, marginBottom: 0.7, marginLeft: 0.55, marginRight: 0.55,
    }, sessionId);
    writeFileSync(join(ROOT, output), Buffer.from(data, 'base64'));
    await send('Target.closeTarget', { targetId });
    console.log(`${output} (${result.result.value} diagrams)`);
  };

  const only = process.argv[2];
  const chosen = DOCUMENTS.filter((d) => !only || d.output.includes(only));
  if (chosen.length === 0) throw new Error(`No document matches "${only}"`);
  for (const d of chosen) await makePdf(d);
} finally {
  chrome.kill();
  await chromeExit;
  rmSync(work, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
}
