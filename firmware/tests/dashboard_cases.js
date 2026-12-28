'use strict';
(() => {
  const test = location.pathname === '/test';
  const width = Number(new URLSearchParams(location.search).get('width'));
  const app = document.querySelector('.app');
  const tagline = app.querySelector('.tagline');
  tagline.textContent += ' · Synthetic test data';
  if (test) document.body.style.width = `${width}px`;
  if (!test && sessionStorage.getItem('wavora-expiry-test')) {
    sessionStorage.removeItem('wavora-expiry-test');
    app.dataset.testResult = 'pass';
    // Keep the new document as the observable result of the redirect.
    return;
  }
  const get = id => document.getElementById(id);
  const assert = (condition, message) => { if (!condition) throw new Error(message); };
  const binary = value => ({quality: value === null ? 'unknown' : 'estimated', value});
  const level = (native, percent) => ({quality: native === null ? 'unknown' : 'estimated', native, percent});
  const row = (id, enabled, power, mode, brightness = level(null, null), temperature = level(null, null)) =>
    ({id, enabled, power: binary(power), mode: binary(mode), brightness, temperature});
  const rows = [
    row('test-a', true, 'on', 'normal', level(5, 83), level(0, 0)),
    row('test-b', true, 'on', 'night'),
    row('test-c', false, 'off', null),
    row('test-d', true, null, null),
    row('test-e', true, 'off', null),
    row('test-f', true, 'on', 'normal')
  ];
  const devices = rows.map((row, i) => ({
    id: row.id, name: i === 0 ? '<img src=x> A long synthetic light name for mobile verification' : `Fixture light ${i + 1}`,
    enabled: true, // deliberately different: the newer snapshot governs
    capabilities: {power: true, relativeBrightness: true, relativeTemperature: true,
      nightMode: i !== 2, temperatureCycle: 'native', temperaturePresetsKelvin: []},
    nativeRanges: {brightness: {min: 0, max: i === 4 ? 10 : 6}, temperature: {min: 0, max: i === 0 ? 10 : 6}}
  }));
  const scenes = ['Cozy', 'Movie', 'Gaming', 'Hangout', 'Late Night', 'Ambient'].map(name => ({
    id: name.toLowerCase().replace(' ', '-'), name, targets: [{deviceId: 'test-a', power: 'on', brightnessPercent: 50},
      {deviceId: 'test-c', power: 'off', brightnessPercent: null}]
  }));
  const state = {configuration: 'ok', bootId: '0123456789abcdef', lastFinished: '00000001', active: true,
    temperaturePreference: 'neutral', devices: rows};
  const jobs = {queue: {pendingCapacity: 4, pendingAvailable: 3, workerReady: true, idsAvailable: true,
    networkAdmission: true}, jobs: [{status: 'pending'}]};
  let responseStatus = test ? 503 : 200;
  let postOutcome = null;
  let jobReadStatus = 200;
  let job;
  let previewPolls = 0;
  const posts = [];
  let pendingPoll;
  let dismissSceneNotice;
  let inFlight = 0;
  let peak = 0;
  const reads = [];
  const realTimer = window.setTimeout.bind(window);
  if (test) {
    window.setTimeout = (callback, ms, ...args) => {
      if ([0, 1200, 8000].includes(ms)) { pendingPoll = callback; return 0; }
      if (ms === 3000) { dismissSceneNotice = callback; return 0; }
      return realTimer(callback, ms, ...args);
    };
  }
  const reply = (status, data) => ({ok: status >= 200 && status < 300, status,
    json: async () => structuredClone(data)});
  window.fetch = async (path, options) => {
    assert(options.credentials === 'same-origin' && options.cache === 'no-store' &&
      options.redirect === 'error', 'unsafe request');
    reads.push(path);
    inFlight++;
    peak = Math.max(peak, inFlight);
    await new Promise(resolve => realTimer(resolve, 5));
    inFlight--;
    if (options.method === 'POST') {
      const {headers} = options;
      assert(reads.at(-2) === '/api/v1/session' && headers['X-CSRF-Token'] === 'a'.repeat(64) &&
        headers['Content-Type'] === 'application/json' && /^[0-9a-f]{32}$/.test(headers['Idempotency-Key']) &&
        !/^0+$/.test(headers['Idempotency-Key']), 'mutation headers');
      const key = headers['Idempotency-Key'];
      assert(!posts.some(post => post.key === key), 'submission keys must be fresh');
      const body = JSON.parse(options.body);
      posts.push({path, body, key});
      if (postOutcome === 'disconnect') throw new TypeError('synthetic interrupted POST');
      if (postOutcome) return reply(503, {error: {code: postOutcome}});
      job = {id: `${state.bootId}-${posts.length.toString(16).padStart(8, '0')}`, status: 'pending'};
      previewPolls = 0;
      return reply(202, job);
    }
    assert(options.method === 'GET', 'unexpected mutation');
    if (job && path === `/api/v1/jobs/${job.id}`) {
      if (!test && ++previewPolls === 2) {
        const {path, body} = posts.at(-1);
        const master = path.endsWith('/master/power'), scene = scenes.find(entry => path.endsWith(`/${entry.id}/activate`));
        if (body.preference) state.temperaturePreference = body.preference;
        const reports = [];
        for (const row of rows.filter(row => path.endsWith(`/${row.id}/enabled`))) {
          Object.assign(row, {enabled: body.enabled, power: binary(null), mode: binary(null),
            brightness: level(null, null), temperature: level(null, null)});
        }
        for (const row of rows.filter(row => row.enabled)) {
          const ranges = devices.find(device => device.id === row.id).nativeRanges;
          const temperature = ['warm', 'neutral', 'cool'].indexOf(state.temperaturePreference) * 50;
          const target = scene?.targets.find(entry => entry.deviceId === row.id);
          const power = master ? body.power : target?.power ?? (path.endsWith(`/${row.id}/actions`) ? body.action : null);
          if (power === 'on' || power === 'off') {
            row.power = binary(power);
            row.mode = binary(target && power === 'on' ? 'normal' : null);
            row.brightness = power === 'on' && target ? level(Math.round(target.brightnessPercent * .06),
              target.brightnessPercent) : level(null, null);
            row.temperature = power === 'on' && target ? level(Math.round(temperature * ranges.temperature.max / 100),
              temperature) : level(null, null);
          }
          if (body.dimension && (path.endsWith(`/${row.id}/targets`) ||
              (path === '/api/v1/targets' && body.deviceIds?.includes(row.id)))) {
            const count = ranges[body.dimension].max;
            const native = Math.round(body.percent * count / 100);
            row[body.dimension] = level(native, Math.round(native * 100 / count));
          }
          if (body.preference && row.power.value === 'on' && row.mode.value === 'normal') {
            row.temperature = level(Math.round(temperature * ranges.temperature.max / 100), temperature);
          }
          if (['brighter', 'dimmer'].includes(power) && row.brightness.native !== null) {
            const max = ranges.brightness.max;
            const native = Math.max(0, Math.min(max, row.brightness.native + (power === 'brighter' ? 1 : -1)));
            row.brightness = level(native, Math.round(native * 100 / max));
          }
          if (body.kind && path.endsWith(`/${row.id}/calibrations`)) {
            row.mode = binary('normal');
            row.brightness = level(0, 0);
            if (body.kind === 'full') row.temperature = level(0, 0);
          }
          if (target || (body.kind && path.endsWith(`/${row.id}/calibrations`))) {
            reports.push({deviceId: row.id, status: 'completed'});
          }
        }
        for (const target of scene?.targets ?? []) {
          if (!rows.find(row => row.id === target.deviceId).enabled) reports.push({deviceId: target.deviceId, status: 'disabled'});
        }
        job.status = 'completed';
        job.result = {status: 'completed', devices: reports};
      }
      return reply(jobReadStatus, jobReadStatus === 200 ? job : {error: {code: 'job_unavailable'}});
    }
    const body = {'/api/v1/health': {status: 'ok', lightingControl: 'serial-and-http'}, '/api/v1/devices': {devices},
      '/api/v1/state': state, '/api/v1/scenes': {scenes}, '/api/v1/jobs': jobs,
      '/api/v1/session': {csrfToken: 'a'.repeat(64)}}[path];
    assert(body, `unexpected endpoint ${path}`);
    return reply(responseStatus, body);
  };
  const select = selector => document.querySelector(selector);
  const all = selector => Array.from(document.querySelectorAll(selector));
  const pressed = id => Array.from(get(id).querySelectorAll('[aria-pressed=true]'), x => x.textContent);
  const card = id => select(`.light[data-device-id=${id}]`);
  const byline = id => card(id).querySelector('.device-meta').textContent;
  const status = () => get('command-status').textContent;
  const warning = () => get('warning-message').textContent;
  const power = id => card(id).querySelector('.power');
  if (!test) return;

  async function waitForPoll() {
    for (let i = 0; i < 100 && !pendingPoll; ++i) await new Promise(resolve => realTimer(resolve, 10));
    assert(pendingPoll, 'poll did not finish');
  }
  async function refresh() {
    const next = pendingPoll;
    pendingPoll = null;
    next();
    await waitForPoll();
  }
  async function clickCommand(node, expectedPath, body, trigger = () => node.click()) {
    const before = posts.length;
    pendingPoll = null;
    const rect = node.getBoundingClientRect();
    trigger();
    assert(status().includes('Submitting') && all('[data-command]').every(button => button.getAttribute('aria-disabled') === 'true'),
      'submission locks all lighting controls synchronously');
    const loading = node.type === 'range' ? node.parentElement.querySelector('[aria-busy=true]') : node;
    assert(all('[data-command][aria-busy=true]').length === 1 && loading?.getAttribute('aria-busy') === 'true' &&
      node.getBoundingClientRect().width === rect.width && node.getBoundingClientRect().height === rect.height,
    'one originating loader; stable dimensions');
    if (node.tagName === 'BUTTON') {
      assert(getComputedStyle((node.closest('.setting') ?? node).querySelector('.spinner')).display !== 'none', 'origin spinner visible');
    }
    trigger();
    select('#master button').click();
    select('.scene-activate').click();
    await waitForPoll();
    assert(posts.length === before + 1 && posts.at(-1).path === `/api/v1/${expectedPath}` &&
      JSON.stringify(posts.at(-1).body) === JSON.stringify(body), 'explicit single submission');
  }
  async function terminal(result = {status: 'completed', devices: []}, status = 'completed') {
    job = {...job, status, result};
    const before = reads.length;
    await refresh();
    assert(reads.slice(before).includes('/api/v1/state') &&
      reads.indexOf('/api/v1/state', before) > reads.indexOf(`/api/v1/jobs/${job.id}`, before),
    'authoritative snapshot refresh follows terminal result');
  }
  async function run() {
    assert(get('dashboard').hidden && !get('initial-spinner').hidden && get('initial-status').textContent === 'Loading dashboard…',
      'initial spinner hides empty dashboard');
    await waitForPoll();
    assert(get('dashboard').hidden && get('initial-spinner').hidden && !get('retry').hidden, 'initial error with Retry');
    responseStatus = 200;
    reads.length = 0;
    pendingPoll = null;
    get('retry').click();
    assert(!get('initial-spinner').hidden, 'retry shows spinner');
    await waitForPoll();
    assert(peak === 1 && reads.join(',') === ['health', 'state', 'devices', 'scenes', 'jobs']
      .map(x => `/api/v1/${x}`).join(','), 'bounded initial reads');
    assert(pressed('master').length === 0 && pressed('preference')[0] === 'Neutral', 'mixed / unknown master');
    assert(byline('test-a') === '83% · Warm' && byline('test-b') === 'Levels unavailable' &&
      byline('test-c') === 'Disabled' && byline('test-d') === 'Power unknown' &&
      byline('test-e') === 'Powered off' && byline('test-f') === 'Levels unknown', 'compact bylines');
    assert(!select('img') && card('test-a').textContent.includes('<img src=x>'), 'names must render as text');
    assert(get('queue').textContent.includes('1 HTTP queued'), 'queue status');
    assert(get('light-count').textContent === 'Estimated: 3 on · 1 off · 1 unknown', 'enabled-only summary');
    assert(!card('test-c').querySelector('button,.chevron'), 'disabled lamp has no power or expansion control');
    assert(power('test-d').textContent === 'Turn on' && !power('test-d').classList.contains('selected'), 'unknown power action');
    card('test-a').querySelector('.expand-head').click();
    assert(!card('test-a').querySelector('.body').hidden, 'accordion opens');
    card('test-b').querySelector('.expand-head').click();
    const night = card('test-b');
    assert(!get('lights').querySelector('.availability,.night-notice') &&
      Array.from(night.querySelectorAll('.body button:not(.action)')).every(button => button.disabled) &&
      night.querySelector('.resync-copy p').textContent === 'Resync required',
      'Night light UI removed, normal controls interlocked');
    assert(select('.master h3').textContent === 'Power' &&
      all('.master h3').some(node => node.textContent.startsWith('Brightness')) &&
      get('scenes-heading').nextElementSibling.textContent === 'Set the atmosphere.' &&
      !get('preference-hint').hidden && get('preference-hint').textContent.includes('Resync required') &&
      card('test-a').querySelector('.resync-copy p').textContent === 'Recalibrate lighting levels.',
    'headings, scene byline, master hint and individual Resync copy');
    assert(get('master-brightness').querySelector('[data-command=master-brighter]').disabled &&
      get('master-brightness').querySelector('[data-command=master-dimmer]').disabled &&
      get('master-brightness').querySelector('input[type=range]').disabled,
    'unknown on-light levels block master brightness');
    assert(!select('.scene-preview') && get('scene-toggle').hidden &&
      getComputedStyle(select('.details-label')).position !== 'absolute' &&
      select('.details-label').textContent === 'Details',
    'single disabled Details control with visible label');
    if (width > 600) {
      assert(power('test-a').getBoundingClientRect().width === 100 &&
        power('test-a').getBoundingClientRect().height === 44 &&
        select('#global-resync button').getBoundingClientRect().width === 100, 'shared action button size');
    }
    get('view-toggle').click();
    assert(get('dashboard').hidden && !get('settings').hidden &&
      get('view-toggle').getAttribute('aria-label') === 'Back to dashboard' &&
      select('.setting[data-device-id=test-c] .availability').getAttribute('aria-checked') === 'false',
    'shared Settings header and disabled switch');
    const footprint = app.getBoundingClientRect();
    const footer = select('.footer').getBoundingClientRect();
    assert(footprint.height >= innerHeight - 29 && footer.bottom <= footprint.bottom &&
      footprint.bottom - footer.bottom <= 25, 'footer at bottom of full-height Settings');
    assert(new Set(all('.lamp-glyph path').map(path => path.getAttribute('d'))).size === 1, 'shared bulb icon');
    assert(select('.setting .lamp-glyph').getBoundingClientRect().width === 44, '44px Settings bulb');
    get('view-toggle').click();
    assert(!get('dashboard').hidden && get('settings').hidden, 'back');
    assert(select('.light .lamp-glyph').getBoundingClientRect().width === 44, '44px Dashboard bulb');
    assert(card('test-f').querySelector('[data-command$=-brighter]').disabled &&
      !card('test-f').querySelector('input[type=range]') &&
      card('test-f').querySelector('[data-command$=temperature-0]').disabled &&
      card('test-e').querySelector('[data-command$=-brighter]').disabled, 'relative versus absolute prerequisites');
    assert(getComputedStyle(get('scenes')).gridTemplateColumns.split(' ').length === (width > 600 ? 6 : 3) &&
      getComputedStyle(select('.master')).gridTemplateColumns.split(' ').length === (width > 600 ? 2 : 1) &&
      app.scrollWidth === app.clientWidth && select('.footer').getBoundingClientRect().top >
        get('lights').getBoundingClientRect().bottom, 'responsive grids, footer flow and no horizontal overflow');
    window.scrollTo(0, Math.min(230, document.documentElement.scrollHeight - innerHeight));
    const scrollBefore = window.scrollY;
    power('test-a').focus({preventScroll: true});
    await clickCommand(power('test-a'), 'devices/test-a/actions', {action: 'off'});
    assert(status().includes('Queued') && byline('test-a') === '83% · Warm', 'queued without optimistic state');
    job.status = 'executing';
    await refresh();
    assert(status().includes('Executing') && power('test-a').getAttribute('aria-busy') === 'true' &&
      document.activeElement === power('test-a') && window.scrollY === scrollBefore, 'executing keeps focus and scroll');
    rows[0].power = binary('off');
    await terminal({status: 'sent', devices: [{status: 'sent'}]});
    assert(status() === '' && get('warning').hidden && byline('test-a') === 'Powered off' &&
      get('scene-message').textContent === `${devices[0].name} · Off` &&
      document.activeElement === power('test-a') && window.scrollY === scrollBefore &&
      !card('test-a').querySelector('.body').hidden, 'terminal refresh keeps focus, scroll and expansion');
    await clickCommand(power('test-a'), 'devices/test-a/actions', {action: 'on'});
    rows[0].power = binary('on');
    await terminal({status: 'sent', devices: [{status: 'sent'}]});
    const slider = card('test-a').querySelector('input[type=range]');
    slider.focus({preventScroll: true});
    const beforeDrag = posts.length;
    slider.dispatchEvent(new PointerEvent('pointerdown', {bubbles: true}));
    for (const draft of [2, 3, 4]) {
      slider.value = draft;
      slider.dispatchEvent(new Event('input', {bubbles: true}));
    }
    await refresh();
    assert(posts.length === beforeDrag && slider === card('test-a').querySelector('input[type=range]') &&
      slider.value === '4', 'drag uses only local draft through background polling');
    await clickCommand(slider, 'devices/test-a/targets', {dimension: 'brightness', percent: 67},
      () => slider.dispatchEvent(new Event('change', {bubbles: true})));
    assert(slider.value === '5' && byline('test-a') === '83% · Warm' &&
      card('test-a').querySelector('[aria-busy=true]').dataset.command === 'test-a-dimmer', 'pending slider shows authority and directional spinner');
    rows[0].brightness = level(4, 67);
    await terminal();
    assert(card('test-a').querySelector('input').value === '4' && window.scrollY === scrollBefore &&
      document.activeElement === card('test-a').querySelector('input') &&
      get('scene-message').textContent === `${devices[0].name} · Brightness updated`,
    'slider uses native range and refreshes in place');
    const same = posts.length;
    const updatedSlider = card('test-a').querySelector('input');
    updatedSlider.dispatchEvent(new Event('change'));
    assert(posts.length === same && !card('test-a').querySelector('[aria-busy=true]'), 'unchanged commit has no command');
    updatedSlider.value = '5';
    await clickCommand(updatedSlider, 'devices/test-a/targets', {dimension: 'brightness', percent: 83},
      () => updatedSlider.dispatchEvent(new Event('change')));
    assert(card('test-a').querySelector('[aria-busy=true]').dataset.command === 'test-a-brighter', 'increase spinner');
    await terminal();
    dismissSceneNotice();
    await clickCommand(card('test-a').querySelector('[data-command$=-brighter]'), 'devices/test-a/actions', {action: 'brighter'});
    await terminal({status: 'sent', devices: [{status: 'sent'}]});
    assert(byline('test-f') === 'Levels unknown' &&
      get('scene-message').textContent === `${devices[0].name} · Brightness updated`,
    'relative step does not invent an estimate');
    dismissSceneNotice();
    await clickCommand(card('test-a').querySelector('[data-command$=-brighter]'), 'devices/test-a/actions', {action: 'brighter'});
    await terminal({status: 'already_at_target', devices: [{deviceId: 'test-a', status: 'already_at_target'}]});
    assert(get('scene-notice').hidden, 'no-op completion does not announce success');
    await clickCommand(card('test-a').querySelector('[data-command$=temperature-1]'),
      'devices/test-a/targets', {dimension: 'temperature', percent: 50});
    rows[0].temperature = level(5, 50);
    await terminal();
    assert(byline('test-a') === '67% · Neutral' &&
      get('scene-message').textContent === `${devices[0].name} · Neutral`, 'temperature maps through 11-level native range');
    assert(card('test-a').querySelector('input[type=range]') &&
      !card('test-a').querySelector('[data-command$=-brighter]').disabled &&
      !card('test-a').querySelector('[data-command$=-dimmer]').disabled,
    'brightness controls remain available after temperature');
    assert(all('#preference button').every(button => button.disabled), 'global preflight blocked by Night light/unknown levels');
    rows[1].power = rows[5].power = binary('off');
    await refresh();
    await clickCommand(select('#preference button:first-child'), 'temperature-preference', {preference: 'warm'});
    assert(pressed('preference')[0] === 'Neutral', 'preference not optimistic');
    state.temperaturePreference = 'warm';
    rows[0].temperature = level(0, 0);
    await terminal();
    assert(pressed('preference')[0] === 'Warm' &&
      get('scene-message').textContent === 'Temperature preference updated', 'global preference follows hub');
    dismissSceneNotice();
    const masterSlider = () => get('master-brightness').querySelector('input[type=range]');
    const masterStep = action => get('master-brightness').querySelector(`[data-command=master-${action}]`);
    assert(masterSlider().value === '67' && get('master-brightness-state').hidden &&
      !masterStep('brighter').disabled && !masterStep('dimmer').disabled &&
      get('master-brightness').getBoundingClientRect().width <= select('.master').getBoundingClientRect().width &&
      app.scrollWidth === app.clientWidth, 'master brightness uses the single eligible estimate');
    masterSlider().focus({preventScroll: true});
    const beforeMasterDrag = posts.length;
    masterSlider().dispatchEvent(new PointerEvent('pointerdown', {bubbles: true}));
    masterSlider().value = '40';
    masterSlider().dispatchEvent(new Event('input', {bubbles: true}));
    await refresh();
    assert(posts.length === beforeMasterDrag && masterSlider().value === '40', 'master drag stays local until commit');
    await clickCommand(masterSlider(), 'targets', {dimension: 'brightness', percent: 50, deviceIds: ['test-a']},
      () => { masterSlider().value = '50'; masterSlider().dispatchEvent(new Event('change', {bubbles: true})); });
    assert(masterSlider().value === '67' && byline('test-a') === '67% · Warm' &&
      masterStep('dimmer').getAttribute('aria-busy') === 'true', 'master slider commit is absolute and directional');
    rows[0].brightness = level(3, 50);
    rows[0].power = binary('on');
    await terminal({status: 'completed', devices: [{deviceId: 'test-a', status: 'completed'}]});
    assert(masterSlider().value === '50' && byline('test-a') === '50% · Warm' &&
      get('scene-message').textContent === 'Brightness updated', 'absolute master brightness refreshes estimates');
    dismissSceneNotice();
    const unchangedMaster = posts.length;
    masterSlider().dispatchEvent(new Event('change'));
    assert(posts.length === unchangedMaster && get('scene-notice').hidden, 'unchanged master commit is a no-op');
    await clickCommand(masterSlider(), 'targets', {dimension: 'brightness', percent: 0, deviceIds: ['test-a']},
      () => { masterSlider().value = '0'; masterSlider().dispatchEvent(new Event('change', {bubbles: true})); });
    rows[0].brightness = level(0, 0);
    await terminal({status: 'completed', devices: [{deviceId: 'test-a', status: 'completed'}]});
    assert(byline('test-a') === '0% · Warm' && power('test-a').textContent === 'On' &&
      masterStep('dimmer').disabled && !masterStep('brighter').disabled,
    'zero percent stays on and disables the dimmer endpoint');
    dismissSceneNotice();
    rows[4].power = binary('on');
    rows[4].mode = binary('normal');
    rows[4].brightness = level(2, 20);
    rows[4].temperature = level(0, 0);
    await refresh();
    assert(!get('master-brightness-state').hidden && get('master-brightness-state').textContent === 'Average' &&
      masterSlider().getAttribute('aria-label') === 'Master brightness, mixed' &&
      masterSlider().value === '10', 'mixed master brightness uses the included average');
    const beforeMixed = posts.length;
    pendingPoll = null;
    masterSlider().value = '50';
    masterSlider().dispatchEvent(new Event('change', {bubbles: true}));
    assert(posts.length === beforeMixed && status().includes('Submitting') &&
      masterStep('brighter').getAttribute('aria-busy') === 'true' &&
      masterStep('dimmer').getAttribute('aria-busy') === 'true',
    'mixed slider commit uses a direction-neutral loader');
    await waitForPoll();
    assert(posts.length === beforeMixed + 1 && posts.at(-1).path === '/api/v1/targets' &&
      JSON.stringify(posts.at(-1).body) === JSON.stringify({dimension: 'brightness', percent: 50, deviceIds: ['test-a', 'test-e']}),
    'mixed commit still sends one common target');
    rows[0].brightness = level(3, 50);
    rows[4].brightness = level(5, 50);
    await terminal({status: 'completed', devices: [{deviceId: 'test-a', status: 'completed'}, {deviceId: 'test-e', status: 'completed'}]});
    assert(get('master-brightness-state').hidden && masterSlider().value === '50' &&
      get('scene-message').textContent === 'Brightness updated', 'common target clears mixed state');
    dismissSceneNotice();
    const beforeRelative = posts.length;
    masterStep('brighter').focus({preventScroll: true});
    const relativeScroll = scrollY;
    pendingPoll = null;
    masterStep('brighter').click();
    assert(status().includes('Submitting') && masterStep('brighter').getAttribute('aria-busy') === 'true',
      'relative master step locks and shows its own loader');
    await waitForPoll();
    await refresh();
    assert(posts.length === beforeRelative + 1 && posts.at(-1).path === '/api/v1/devices/test-a/actions' &&
      posts.at(-1).body.action === 'brighter', 'relative master starts with the first eligible light');
    rows[0].brightness = level(4, 67);
    await terminal({status: 'sent', devices: [{deviceId: 'test-a', status: 'sent'}]});
    await refresh();
    assert(posts.length === beforeRelative + 2 && posts.at(-1).path === '/api/v1/devices/test-e/actions' &&
      posts.at(-1).body.action === 'brighter' && masterStep('brighter').getAttribute('aria-busy') === 'true',
    'relative master continues sequentially after refresh');
    rows[4].brightness = level(6, 60);
    await terminal({status: 'sent', devices: [{deviceId: 'test-e', status: 'sent'}]});
    assert(byline('test-a') === '67% · Warm' && byline('test-e') === '60% · Warm' &&
      !get('master-brightness-state').hidden, 'relative steps keep each light on its native range');
    assert(get('scene-message').textContent === 'Brightness updated' &&
      document.activeElement === masterStep('brighter') && scrollY === relativeScroll,
    'relative master success preserves focus and scroll');
    dismissSceneNotice();
    postOutcome = 'queue_full';
    pendingPoll = null;
    masterStep('brighter').click();
    await waitForPoll();
    await refresh();
    assert(warning().includes('Queue full · Not submitted'), 'relative submission failure stays visible');
    postOutcome = null;
    get('dismiss').click();
    const beforeRelativeRetry = posts.length;
    pendingPoll = null;
    masterStep('brighter').click();
    assert(status().includes('Submitting') && masterStep('brighter').getAttribute('aria-busy') === 'true',
      'new relative click starts a fresh sequence');
    await waitForPoll();
    assert(posts.length === beforeRelativeRetry, 'fresh relative sequence waits for a new snapshot');
    await refresh();
    assert(posts.length === beforeRelativeRetry + 1 && posts.at(-1).path === '/api/v1/devices/test-a/actions' &&
      posts.at(-1).body.action === 'brighter', 'new relative click restarts from the first eligible light');
    rows[0].brightness = level(5, 83);
    await terminal({status: 'sent', devices: [{deviceId: 'test-a', status: 'sent'}]});
    await refresh();
    rows[4].brightness = level(7, 70);
    await terminal({status: 'sent', devices: [{deviceId: 'test-e', status: 'sent'}]});
    dismissSceneNotice();
    rows[0].brightness = level(4, 67);
    rows[4].brightness = level(6, 60);
    await refresh();
    const beforePartial = posts.length;
    pendingPoll = null;
    masterStep('dimmer').click();
    await waitForPoll();
    await refresh();
    assert(posts.at(-1).path === '/api/v1/devices/test-a/actions' && posts.at(-1).body.action === 'dimmer',
      'relative decrease starts without a common target');
    rows[0].brightness = level(3, 50);
    await terminal({status: 'sent', devices: [{deviceId: 'test-a', status: 'sent'}]});
    await refresh();
    await terminal({status: 'command_failed', devices: [
      {deviceId: 'test-e', status: 'command_failed', execution: {radioOutcome: 'uncertain'}}]}, 'failed');
    await refresh();
    assert(posts.length === beforePartial + 2 && warning().includes('1 of 2 completed') &&
      warning().includes('Not retried') && get('scene-notice').hidden,
    'partial relative failure stops without success or replay');
    get('dismiss').click();
    rows[4].power = binary('off');
    rows[4].mode = binary(null);
    rows[4].brightness = level(null, null);
    rows[0].brightness = level(3, 50);
    await refresh();
    rows[0].brightness = level(null, null);
    await refresh();
    assert(masterStep('brighter').disabled && masterStep('dimmer').disabled && !masterSlider() &&
      !get('preference-hint').hidden, 'unknown brightness blocks master brightness');
    rows[0].brightness = level(3, 50);
    await refresh();
    const beforeMasterReboot = posts.length;
    pendingPoll = null;
    masterStep('brighter').click();
    await waitForPoll();
    await refresh();
    assert(posts.length === beforeMasterReboot + 1, 'relative master posts the first light before reboot');
    rows[0].brightness = level(4, 67);
    state.bootId = '2123456789abcdef';
    await terminal({status: 'sent', devices: [{deviceId: 'test-a', status: 'sent'}]});
    assert(posts.length === beforeMasterReboot + 1 && warning().includes('Hub restarted') &&
      warning().includes('Remaining lights not submitted'), 'reboot stops remaining relative steps');
    get('dismiss').click();
    state.bootId = '0123456789abcdef';
    rows[0].brightness = level(3, 50);
    await refresh();
    get('view-toggle').click();
    const availability = () => select('.setting[data-device-id=test-c] .availability');
    await clickCommand(availability(), 'devices/test-c/enabled', {enabled: true});
    assert(availability().getAttribute('aria-checked') === 'false' &&
      getComputedStyle(availability().closest('.setting').querySelector('.lamp-glyph .spinner')).display !== 'none', 'bulb loader and no optimistic change');
    Object.assign(rows[2], {enabled: true, power: binary(null), mode: binary(null)});
    await terminal();
    assert(availability().getAttribute('aria-checked') === 'true' && byline('test-c') === 'Power unknown' &&
      get('scene-message').textContent === 'Fixture light 3 enabled',
      're-enable uses authoritative unknown estimates');
    await clickCommand(availability(), 'devices/test-c/enabled', {enabled: false});
    rows[2].enabled = false;
    await terminal();
    assert(availability().getAttribute('aria-checked') === 'false' && !power('test-c'), 'disabled device excluded again');
    await clickCommand(availability(), 'devices/test-c/enabled', {enabled: true});
    await terminal({status: 'storage_unchanged', devices: [{deviceId: 'test-c', status: 'storage_unchanged'}]}, 'failed');
    assert(availability().getAttribute('aria-checked') === 'false' && warning().includes('not saved'),
      'failed persistence never moves the switch');
    get('dismiss').click();
    get('view-toggle').click();
    await clickCommand(power('test-d'), 'devices/test-d/actions', {action: 'on'});
    assert(byline('test-d') === 'Power unknown', 'unknown estimate stays unknown during job');
    await terminal({status: 'radio_error', devices: [{status: 'radio_error', radioOutcome: 'uncertain'}]}, 'failed');
    assert(warning().includes('Transmission uncertain') && byline('test-d') === 'Power unknown' &&
      !get('warning').hidden && get('scene-message').textContent !== 'Fixture light 4 · On',
    'uncertain RF, no fabricated estimate or success notice');
    get('dismiss').click();
    assert(get('warning').hidden, 'warning can be dismissed');
    await clickCommand(select('#master button:last-child'), 'master/power', {power: 'off'});
    await terminal({status: 'interrupted', devices: [{status: 'not_attempted'}]}, 'failed');
    assert(warning().includes('failed or was interrupted'), 'failed job feedback');
    await clickCommand(select('#master button:first-child'), 'master/power', {power: 'on'});
    jobReadStatus = 410;
    await refresh();
    jobReadStatus = 200;
    assert(warning().includes('expired · Outcome unknown'), 'expired job is uncertain');
    await clickCommand(select('.scene-activate'), 'scenes/cozy/activate', {});
    assert(!select('.scene-activate').classList.contains('selected') && get('scene-toggle').hidden, 'no early scene selection');
    rows[0].brightness = level(3, 50);
    await terminal({status: 'completed', devices: [{deviceId: 'test-a', status: 'completed'}, {deviceId: 'test-c', status: 'disabled'}]});
    assert(select('.scene-activate').classList.contains('selected') && !get('scene-toggle').hidden &&
      get('scene-details').hidden && !get('scene-notice').hidden, 'one-click scene selected after confirmed estimate');
    dismissSceneNotice();
    assert(get('scene-notice').hidden && select('.scene-activate').classList.contains('selected'), 'scene notice expires independently');
    const beforeDetails = posts.length;
    get('scene-toggle').click();
    assert(posts.length === beforeDetails && all('#scene-details li').length === 2 &&
      all('#scene-details .target-value').map(node => node.textContent).join(',') === '50%,Off' &&
      select('#scene-details .excluded').textContent.includes('(Disabled)') &&
      get('scene-toggle').getAttribute('aria-expanded') === 'true', 'single Details control, no RF, sparse targets');
    const pop = get('scene-details').getBoundingClientRect();
    assert(pop.left >= 0 && pop.right <= document.documentElement.clientWidth &&
      pop.top >= 0 && pop.bottom <= innerHeight && !select('#scene-details svg:not(#scene-close svg)'),
    'floating Details fits viewport without target icons');
    document.dispatchEvent(new KeyboardEvent('keydown', {key: 'Escape'}));
    assert(get('scene-details').hidden && document.activeElement === get('scene-toggle'), 'Escape closes Details and restores focus');
    get('scene-toggle').click();
    get('scene-toggle').click();
    assert(get('scene-details').hidden, 'Details toggles closed');
    get('scene-toggle').click();
    get('scene-close').click();
    assert(get('scene-details').hidden, 'Details close button');
    get('scene-toggle').click();
    get('scenes-heading').dispatchEvent(new PointerEvent('pointerdown', {bubbles: true}));
    assert(get('scene-details').hidden && posts.length === beforeDetails, 'outside click closes without mutation');
    get('scene-toggle').click();
    rows[3].power = binary('off'); // omitted from the scene
    await refresh();
    assert(select('.scene-activate').classList.contains('selected'), 'unrelated changes preserve selection');
    rows[2].enabled = true;
    await refresh();
    assert(get('scene-toggle').hidden && get('scene-details').hidden, 'relevant availability change clears scene');
    rows[2].enabled = false;
    await refresh();
    await clickCommand(select('.scene-activate'), 'scenes/cozy/activate', {});
    await terminal({status: 'completed', devices: [{deviceId: 'test-a', status: 'completed'}, {deviceId: 'test-c', status: 'disabled'}]});
    rows[0].brightness = level(2, 33);
    await refresh();
    assert(!select('.scene-activate').classList.contains('selected'), 'target change clears scene');
    await clickCommand(select('.scene-activate'), 'scenes/cozy/activate', {});
    rows[0].brightness = level(3, 50);
    await terminal({status: 'completed', devices: [{deviceId: 'test-a', status: 'completed'}, {deviceId: 'test-c', status: 'disabled'}]});
    dismissSceneNotice();
    await clickCommand(masterSlider(), 'targets', {dimension: 'brightness', percent: 67, deviceIds: ['test-a']},
      () => { masterSlider().value = '67'; masterSlider().dispatchEvent(new Event('change', {bubbles: true})); });
    rows[0].brightness = level(4, 67);
    await terminal({status: 'completed', devices: [{deviceId: 'test-a', status: 'completed'}]});
    assert(!select('.scene-activate').classList.contains('selected') && get('scene-toggle').hidden,
      'master brightness clears unsupported scene selection');
    dismissSceneNotice();
    rows[0].brightness = level(3, 50);
    await refresh();
    await clickCommand(select('.scene-activate'), 'scenes/cozy/activate', {});
    rows[0].brightness = level(3, 50);
    await terminal({status: 'completed', devices: [{deviceId: 'test-a', status: 'completed'}, {deviceId: 'test-c', status: 'disabled'}]});
    state.bootId = '1123456789abcdef';
    await refresh();
    assert(get('scene-toggle').hidden && !power('test-c'), 'new boot clears scene while honoring stored availability');
    for (const scene of scenes) {
      await clickCommand(select(`[data-command="scene-${scene.id}"]`), `scenes/${scene.id}/activate`, {});
      await terminal({status: 'completed', devices: [{deviceId: 'test-a', status: 'completed'},
        {deviceId: 'test-c', status: 'disabled'}]});
      assert(get('scene-message').textContent === `${scene.name} applied`, 'all scenes announce successful terminal results');
    }
    const modal = get('resync-dialog'), form = get('resync-form');
    const global = () => select('#global-resync button');
    const individual = () => card('test-a').querySelector('.resync-row button');
    const done = id => ({kind: 'calibration', status: 'completed', devices: [{deviceId: id, status: 'completed'}]});
    async function startResync(node, kind, id) {
      const start = posts.length;
      node.click();
      assert(modal.open && posts.length === start && form.elements.kind.value === 'full' &&
        node.classList.contains('open'), 'Resync opens with no mutation');
      form.elements.kind.value = kind;
      form.dispatchEvent(new Event('change'));
      pendingPoll = null;
      get('resync-confirm').click();
      get('resync-confirm').click();
      await waitForPoll();
      assert(posts.length === start && node.getAttribute('aria-busy') === 'true' &&
        getComputedStyle(node.querySelector('.spinner')).display !== 'none' &&
        getComputedStyle(node.querySelector('.command-label')).visibility === 'hidden',
      'lock and fresh snapshot before dispatch');
      await refresh();
      assert(posts.length === start + 1 && posts.at(-1).path === `/api/v1/devices/${id}/calibrations` &&
        posts.at(-1).body.kind === kind, 'one deliberate calibration POST');
    }
    const beforeModal = posts.length;
    global().focus({preventScroll: true});
    const modalScroll = scrollY;
    global().click();
    assert(get('resync-description').textContent.includes('(1 light included · 5 excluded)') &&
      modal.getBoundingClientRect().width <= width && document.activeElement === get('resync-title') &&
      form.elements.kind.value === 'full',
    'global eligibility, responsive modal, heading focus');
    const closed = new Promise(resolve => modal.addEventListener('close', resolve, {once: true}));
    get('resync-cancel').click();
    await closed;
    assert(!modal.open && posts.length === beforeModal && document.activeElement === global() &&
      scrollY === modalScroll && get('resync-description').textContent.startsWith('Reset brightness') &&
      global().querySelector('.command-slot svg') && !global().classList.contains('open'),
    'cancel preserves focus and position without dispatch');
    for (const dismiss of [
      () => get('resync-close').click(),
      () => modal.dispatchEvent(new KeyboardEvent('keydown', {key: 'Escape', bubbles: true})),
      () => {
        modal.dispatchEvent(new PointerEvent('pointerdown', {clientX: 0, clientY: 0}));
        modal.dispatchEvent(new MouseEvent('click', {clientX: 0, clientY: 0}));
      }
    ]) {
      global().click();
      const closed = new Promise(resolve => modal.addEventListener('close', resolve, {once: true}));
      dismiss();
      assert(!modal.open, 'modal dismissed');
      await closed;
      assert(posts.length === beforeModal && document.activeElement === global(), 'dismissal never submits and restores focus');
    }
    await startResync(individual(), 'brightness', 'test-a');
    await terminal(done('test-a'));
    assert(get('scene-message').textContent === `${devices[0].name} resynced`, 'individual Resync completion');
    rows[1].power = binary('on');
    rows[3].power = binary(null);
    await refresh();
    await startResync(global(), 'full', 'test-a');
    const beforeNext = posts.length;
    await terminal(done('test-a'));
    assert(posts.length === beforeNext && global().getAttribute('aria-busy') === 'true', 'batch waits for refresh and retains lock');
    await refresh();
    assert(posts.length === beforeNext + 1 && posts.at(-1).path.endsWith('/test-b/calibrations'), 'second eligible device only');
    await terminal({kind: 'calibration', status: 'command_failed', devices: [
      {deviceId: 'test-b', status: 'command_failed', execution: {radioOutcome: 'uncertain'}}]}, 'failed');
    await refresh();
    assert(posts.length === beforeNext + 1 && warning().includes('1 of 2 completed') &&
      warning().includes('Not retried'), 'partial uncertainty stops batch without replay');
    await startResync(global(), 'full', 'test-a');
    const beforeReboot = posts.length;
    state.bootId = '2123456789abcdef';
    await terminal(done('test-a'));
    await refresh();
    assert(posts.length === beforeReboot && warning().includes('Hub restarted'), 'reboot cancels remaining batch');
    postOutcome = 'queue_full';
    await clickCommand(power('test-a'), 'devices/test-a/actions', {action: 'off'});
    assert(warning().includes('Queue full · Not submitted'), 'definite queue rejection');
    postOutcome = 'worker_unavailable';
    await clickCommand(power('test-a'), 'devices/test-a/actions', {action: 'off'});
    assert(warning().includes('Lighting unavailable · Not submitted'), 'definite worker rejection');
    postOutcome = 'disconnect';
    await clickCommand(power('test-a'), 'devices/test-a/actions', {action: 'off'});
    const afterDisconnect = posts.length;
    assert(warning().includes('Submission outcome unknown · Not retried') && power('test-a') === null,
      'uncertain POST clears controls until fresh state');
    postOutcome = null;
    await refresh();
    assert(posts.length === afterDisconnect && !power('test-a').disabled, 'fresh state without replay');
    await clickCommand(power('test-a'), 'devices/test-a/actions', {action: 'off'});
    jobReadStatus = 503;
    await refresh();
    assert(status().includes('Job status unavailable'), 'temporarily unavailable result is still tracked');
    jobReadStatus = 404;
    await refresh();
    jobReadStatus = 200;
    assert(warning().includes('Job unavailable · Outcome unknown') && posts.length === afterDisconnect + 1,
      'job lookup loss never resubmits');
    rows[1].power = rows[3].power = rows[4].power = rows[5].power = binary('on');
    await refresh();
    assert(pressed('master')[0] === 'All on', 'disabled lights excluded from master');
    assert(!card('test-a').querySelector('.body').hidden, 'accordion persists across polls');
    rows.forEach(row => { if (row.enabled) row.power = binary('off'); });
    await refresh();
    assert(pressed('master')[0] === 'All off', 'all enabled estimated off');
    assert(get('master-brightness').querySelector('[data-command=master-brighter]').disabled &&
      get('master-brightness').querySelector('[data-command=master-dimmer]').disabled &&
      !get('master-brightness').querySelector('input[type=range]'),
    'no eligible lights disable master brightness');
    rows.forEach(row => { row.enabled = false; });
    await refresh();
    assert(get('light-count').textContent === 'No enabled lights' && pressed('master').length === 0 &&
      all('#master button,.scene-activate').every(button => button.disabled) &&
      all('.setting .availability').every(button => !button.disabled), 'all disabled with recovery through Settings');
    state.configuration = 'fault';
    await refresh();
    assert(get('connection').textContent.includes('Configuration fault') && byline('test-c') === 'Availability unknown',
      'configuration fault is not disabled');
    state.configuration = 'unavailable';
    jobs.queue.workerReady = false;
    await refresh();
    assert(get('connection').textContent === 'Light settings unavailable', 'settings pending');
    state.configuration = 'ok';
    await refresh();
    assert(get('connection').textContent === 'Lighting worker unavailable', 'hub health is not worker readiness');
    responseStatus = 503;
    await refresh();
    assert(get('connection').textContent.includes('Hub unavailable') && pressed('master').length === 0 &&
      byline('test-a') === 'Availability unknown', 'failed reads clear authoritative status');
    responseStatus = 200;
    jobs.queue.workerReady = true;
    await refresh();
    assert(get('connection').textContent === 'Hub connected' && peak === 1, 'recovery without overlapping requests');
    rows[0].enabled = rows[1].enabled = true;
    rows[0].power = rows[1].power = binary('on');
    await refresh();
    await startResync(global(), 'full', 'test-a');
    job = {...job, status: 'completed', result: done('test-a')};
    const beforeExpiry = posts.length;
    responseStatus = 401;
    const observer = new MutationObserver(() => {
      if (get('connection').textContent.includes('Session expired') && all('.light').length === 0) {
        if (posts.length === beforeExpiry) sessionStorage.setItem('wavora-expiry-test', 'cleared');
        observer.disconnect();
      }
    });
    observer.observe(app, {childList: true, subtree: true});
    pendingPoll();
  }
  run().catch(error => { app.dataset.testResult = error.message; });
})();
