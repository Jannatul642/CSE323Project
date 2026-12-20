/*
 * Records the OSight demo video (about 3 minutes) with Playwright.
 *
 * The terminal scenes execute the real `osight` binary and `make test` and
 * replay their captured output with a typing effect; the dashboard scenes
 * drive the real web/index.html. Captions replace a voice-over.
 *
 *   node tools/record_demo.js <output-dir>      # writes demo.webm
 */
const { chromium } = require('playwright');
const { execSync } = require('child_process');
const path = require('path');
const fs = require('fs');

const root = path.resolve(__dirname, '..');
const outDir = path.resolve(process.argv[2] || path.join(root, 'docs'));
fs.mkdirSync(outDir, { recursive: true });
const sleep = ms => new Promise(r => setTimeout(r, ms));

function capture(cmd) {
  try { return execSync(cmd + ' 2>&1', { cwd: root, encoding: 'utf8' }); }
  catch (e) { return String(e.stdout || e.message); }
}

const OVERLAY_CSS = `
html, body { background: #0a0f1e; }
#ov { position: fixed; inset: 0; z-index: 50; display: none; }
#ov.on { display: block; }
#card { position: absolute; inset: 0; display: none; flex-direction: column; align-items: center; justify-content: center; text-align: center;
        background: radial-gradient(900px 500px at 50% 30%, #1a2a6a 0%, #0a0f1e 70%); color: #e9edf8; font-family: system-ui, sans-serif; }
#card.on { display: flex; }
#card h1 { font-size: 96px; margin: 0; letter-spacing: -0.03em; } #card h1 span { color: #6ef0c6; }
#card p { font-size: 28px; color: #94a1c2; margin: 14px 0 0; max-width: 900px; }
#card .pills { display: flex; gap: 12px; margin-top: 34px; flex-wrap: wrap; justify-content: center; }
#card .pills b { font: 600 18px ui-monospace, Menlo, monospace; border: 1px solid #26335a; border-radius: 999px; padding: 8px 18px; color: #cfd8f3; }
#term { position: absolute; inset: 0; display: none; background: #070b16; padding: 26px 34px 100px; }
#term.on { display: block; }
#term .bar { color: #5f6c91; font: 14px ui-monospace, Menlo, monospace; margin-bottom: 12px; }
#term .bar i { display: inline-block; width: 12px; height: 12px; border-radius: 50%; margin-right: 8px; }
#tt { margin: 0; color: #dbe3ff; font: 14.5px/1.38 ui-monospace, "SF Mono", Menlo, Consolas, "Liberation Mono", monospace; white-space: pre-wrap; overflow: hidden; height: 560px; }
#tt .p { color: #6ef0c6; } #tt .c { color: #fff; font-weight: 700; } #tt .h { color: #ffd866; } #tt .ok { color: #7ee2a0; }
#cap { position: fixed; left: 50%; bottom: 26px; transform: translateX(-50%); z-index: 60; max-width: 1020px; text-align: center; display: none;
       background: rgba(6,10,22,.92); border: 1px solid #2c3b6e; color: #fff; font: 600 23px/1.35 system-ui, sans-serif; padding: 12px 26px; border-radius: 14px; }
#cap.on { display: block; }
`;

async function main() {
  const out = {
    rr:    capture('./osight sched rr'),
    srtf:  capture('./osight sched srtf'),
    lru:   capture('./osight page lru'),
    belady: capture('./osight belady'),
    banker: capture('./osight banker --req 1 1 0 2 --req 4 3 3 0 --req 0 0 2 0'),
    phil:  capture('./osight sync phil'),
    race:  capture('./osight sync race'),
    pc:    capture('./osight sync pc'),
    test:  capture('make test'),
  };

  const browser = await chromium.launch();
  const ctx = await browser.newContext({ viewport: { width: 1280, height: 720 }, recordVideo: { dir: outDir, size: { width: 1280, height: 720 } } });
  const page = await ctx.newPage();
  await page.goto('file://' + path.join(root, 'web', 'index.html'));
  await page.addStyleTag({ content: OVERLAY_CSS });
  await page.evaluate(() => {
    document.body.insertAdjacentHTML('beforeend',
      '<div id="ov"><div id="card"></div><div id="term"><div class="bar"><i style="background:#ff5f57"></i><i style="background:#febc2e"></i><i style="background:#28c840"></i> osight - bash</div><pre id="tt"></pre></div></div><div id="cap"></div>');
    window.$ov = document.getElementById('ov');
    window.tt = document.getElementById('tt');
    window.wait = ms => new Promise(r => setTimeout(r, ms));
    window.showCard = html => { const c = document.getElementById('card'); c.innerHTML = html; c.classList.add('on'); document.getElementById('term').classList.remove('on'); $ov.classList.add('on'); };
    window.showTerm = () => { document.getElementById('card').classList.remove('on'); document.getElementById('term').classList.add('on'); $ov.classList.add('on'); };
    window.hideOv = () => { $ov.classList.remove('on'); };
    window.setCap = t => { const c = document.getElementById('cap'); if (!t) { c.classList.remove('on'); return; } c.textContent = t; c.classList.add('on'); };
    window.termClear = () => { tt.innerHTML = ''; };
    window.termType = async cmd => {
      const p = document.createElement('span'); p.className = 'p'; p.textContent = '$ '; tt.appendChild(p);
      const c = document.createElement('span'); c.className = 'c'; tt.appendChild(c);
      for (const ch of cmd) { c.textContent += ch; await wait(38); }
      tt.appendChild(document.createTextNode('\n')); await wait(350);
    };
    window.termPrint = async (text, per) => {
      for (const line of text.replace(/\n$/, '').split('\n')) {
        const s = document.createElement('span');
        if (/^==|^#####/.test(line)) s.className = 'h';
        else if (/ALL MATCH|0 failed|GRANTED/.test(line)) s.className = 'ok';
        s.textContent = line + '\n'; tt.appendChild(s); await wait(per);
      }
    };
  });
  const cap = async (t, ms) => { await page.evaluate(x => setCap(x), t); if (ms) await sleep(ms); };
  const run = async (cmd, text, per = 45) => {
    await page.evaluate(() => termClear());
    await page.evaluate(c => termType(c), cmd);
    await page.evaluate(([t, p]) => termPrint(t, p), [text, per]);
  };
  const scrollTo = async y => { await page.evaluate(v => window.scrollTo({ top: v, behavior: 'smooth' }), y); await sleep(700); };
  const play = async (which, ms) => { await page.evaluate(w => OSightUI.play(w), which); await sleep(ms); };

  /* ---------- 1. title ---------- */
  await page.evaluate(() => showCard('<h1>OS<span>ight</span></h1><p>Operating-system algorithms, simulated in C and visualised in the browser</p><div class="pills"><b>CPU scheduling</b><b>Page replacement</b><b>Belady\'s anomaly</b><b>Banker\'s algorithm</b><b>Real threads</b></div>'));
  await cap('CSE323 Operating Systems Design - solo project by Jannatul Ferdous Mim, ID 1912919042', 6500);
  await cap('');

  /* ---------- 2. CPU scheduling in the terminal ---------- */
  await page.evaluate(() => showTerm());
  await cap('The engine is plain C99. First, Round Robin with a 4-unit quantum on four processes.');
  await run('./osight sched rr', out.rr, 55);
  await cap('Gantt chart, then waiting, turnaround and response time per process. Average wait: 11.75, with 7 context switches.', 6500);
  await run('./osight sched srtf', out.srtf, 55);
  await cap('Shortest Remaining Time First on the same workload: average wait drops to 6.5. This matches the textbook answer.', 7000);

  /* ---------- 3. dashboard: scheduling ---------- */
  await page.evaluate(() => hideOv());
  await page.evaluate(() => { OSightUI.tab('sched'); OSightUI.S.speed = 4; });
  await scrollTo(190);
  await cap('The same engine output drives this dashboard. Pick a policy and press play: the white cursor is the clock.', 4200);
  await cap('SRTF: P1 is preempted when the shorter P2 arrives, then resumes after P4.');
  await page.evaluate(() => OSightUI.sched(2));            // SRTF
  await play('sched', 8200);
  await cap('Round Robin trades a worse average wait for fairness and quick first responses.');
  await page.evaluate(() => OSightUI.sched(4));            // RR
  await play('sched', 8200);
  await cap('Multilevel feedback queue: new jobs start at the top level and are demoted when they use their quantum.');
  await page.evaluate(() => OSightUI.sched(5));            // MLFQ
  await play('sched', 8800);
  await scrollTo(760);
  await cap('Every policy side by side. Click a bar to jump to that algorithm.', 4800);
  await cap('');

  /* ---------- 4. paging in the terminal ---------- */
  await page.evaluate(() => { showTerm(); });
  await scrollTo(0);
  await cap('Page replacement: a 20-page reference string with 3 frames.');
  await run('./osight page lru', out.lru, 70);
  await cap('X marks a page fault. LRU faults 12 times. FIFO faults 15 and Optimal 9.', 5500);
  await run('./osight belady', out.belady, 120);
  await cap("Belady's anomaly: with FIFO, going from 3 to 4 frames makes faults go UP, from 9 to 10. LRU never does.", 8000);

  /* ---------- 5. dashboard: paging + Belady ---------- */
  await page.evaluate(() => hideOv());
  await page.evaluate(() => { OSightUI.tab('page'); OSightUI.page(0); });
  await scrollTo(190);
  await cap('FIFO, step by step. Red cells are faults that load a page, green chips are hits.');
  await play('page', 8800);
  await cap('Optimal looks at the future, so it is the lower bound the other algorithms chase.');
  await page.evaluate(() => OSightUI.page(2));             // OPT
  await play('page', 7600);
  await page.evaluate(() => OSightUI.tab('belady'));
  await scrollTo(150);
  await cap("Belady's anomaly drawn from the engine's output: the FIFO line rises when memory grows from 3 to 4 frames.", 6800);
  await cap('');

  /* ---------- 6. Banker ---------- */
  await page.evaluate(() => showTerm());
  await scrollTo(0);
  await cap("Deadlock avoidance: Banker's algorithm. Three requests arrive in order.");
  await run('./osight banker --req 1 1 0 2 --req 4 3 3 0 --req 0 0 2 0', out.banker, 70);
  await cap('P1 is granted. P4 must wait. P0 asks for resources that ARE free, but is denied: granting them would leave no safe order.', 8000);
  await page.evaluate(() => hideOv());
  await page.evaluate(() => { OSightUI.tab('bank'); });
  await scrollTo(190);
  await cap('The safety check replayed: each process finishes, releases its resources, and the free pool grows.');
  await play('bank', 8200);
  await cap('');

  /* ---------- 6b. synchronization with real threads ---------- */
  await page.evaluate(() => showTerm());
  await scrollTo(0);
  await cap('Synchronization on real POSIX threads. Five philosophers each take their left fork, then reach for the right.');
  await run('./osight sync phil', out.phil, 90);
  await cap('A genuine deadlock: every philosopher holds one fork and waits for the next. A timed lock detects it. Taking the lower-numbered fork first breaks the cycle.', 8500);
  await run('./osight sync race', out.race, 90);
  await cap('A race condition: four threads increment one counter. Without a lock many updates are lost; with a mutex the total is exact.', 7500);
  await run('./osight sync pc', out.pc, 90);
  await cap('Producer-consumer with two semaphores and a mutex: nothing lost, duplicated or out of order, and the buffer never overflows.', 7500);
  await page.evaluate(() => hideOv());
  await page.evaluate(() => { OSightUI.tab('sync'); OSightUI.phil('naive'); });
  await scrollTo(190);
  await cap('The dashboard replays the circular wait forming, then the ordered-fork fix.');
  await sleep(5200);
  await page.evaluate(() => OSightUI.phil('ordered'));
  await sleep(5200);
  await cap('');

  /* ---------- 7. testing ---------- */
  await page.evaluate(() => showTerm());
  await scrollTo(0);
  await cap('How do I know it is right? make test runs four layers of checks.');
  await run('make test', out.test, 220);
  await cap('Textbook answers, randomised invariants under AddressSanitizer, the thread demos under ThreadSanitizer, and an independent Python model that must match every result.', 10000);

  /* ---------- 8. close ---------- */
  await page.evaluate(() => showCard('<h1>OS<span>ight</span></h1><p>6 schedulers - 4 page-replacement policies - Belady\'s anomaly - Banker\'s algorithm - deadlock and race demos</p><div class="pills"><b>C99</b><b>0 dependencies</b><b>100k+ automated checks</b><b>real POSIX threads</b><b>browser dashboard</b></div>'));
  await cap('Jannatul Ferdous Mim - ID 1912919042 - thank you for watching', 6000);

  const vpath = await page.video().path();
  await ctx.close();
  await browser.close();
  const target = path.join(outDir, 'demo.webm');
  fs.renameSync(vpath, target);
  console.log('recorded', target);
}
main().catch(e => { console.error(e); process.exit(1); });
