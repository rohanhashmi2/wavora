#pragma once

namespace wavora {
namespace web {

constexpr char kDashboardScript[] = R"JS(
(() => {
  'use strict';
  const paths = {
    lamp: '<path d="M9 18h6m-5 4h4m-5-7c0-2-3-3-3-6a6 6 0 0 1 12 0c0 3-3 4-3 6z"/>',
    info: '<circle cx="12" cy="12" r="9"/><path d="M12 11v5m0-8h.01"/>',
    settings: '<circle cx="12" cy="12" r="3"/><path d="M10 3h4l.7 2.5 2 .9 2.4-1.1 2 3.4-1.8 1.8v3l1.8 1.8-2 3.4-2.4-1.1-2 .9-.7 2.5h-4l-.7-2.5-2-.9-2.4 1.1-2-3.4 1.8-1.8v-3L3 8.7l2-3.4 2.4 1.1 2-.9Z"/>',
    refresh: '<path d="M21 12a9 9 0 1 1-2.6-6.3"/><path d="M21 4v6h-6"/>',
    close: '<path d="m6 6 12 12M18 6 6 18"/>',
    plus: '<path d="M5 12h14M12 5v14"/>',
    minus: '<path d="M5 12h14"/>',
    back: '<path d="M20 12H4m7-7-7 7 7 7"/>',
    up: '<path d="m6 15 6-6 6 6"/>',
    down: '<path d="m6 9 6 6 6-6"/>',
    cozy: '<path d="M12 2c2 6 8 8 8 13a8 8 0 0 1-16 0c0-4 2-6 5-9 0 4 2 5 3 6 2-4 1-7 0-10z"/>',
    movie: '<path d="m3 8 17-5 1 5-17 5zM4 13h17v8H4zM8 7l3 4m3-6 3 4"/>',
    gaming: '<path d="M7 7h10c4 0 5 6 5 9 0 4-4 3-6 0H8c-2 3-6 4-6 0 0-3 1-9 5-9zM6 12h5m-2.5-2.5v5M16 12h.1M19 14h.1"/>',
    hangout: '<circle cx="9" cy="7" r="3"/><circle cx="17" cy="8" r="2.5"/><path d="M3 20v-3a6 6 0 0 1 12 0v3M17 13a5 5 0 0 1 5 5v2"/>',
    'late-night': '<path d="M20 15A9 9 0 0 1 9 4a9 9 0 1 0 11 11z"/>',
    ambient: '<path d="m12 2 2.5 7.5L22 12l-7.5 2.5L12 22l-2.5-7.5L2 12l7.5-2.5z"/>'
  };
  const icon = key => {
    const node = element('span', 'chevron');
    // Only local, fixed artwork is inserted as markup. API strings use textContent.
    node.innerHTML = '<svg aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round">' +
      (Object.hasOwn(paths, key) ? paths[key] : paths.ambient) + '</svg>';
    return node.firstChild;
  };
  const get = id => document.getElementById(id);
  const opened = new Set();
  const temperatures = ['Warm', 'Neutral', 'Cool'];
  const estimate = (field, allowed) => field?.quality === 'estimated' && allowed.includes(field.value) ? field.value : null;
  const percent = field => field?.quality === 'estimated' && Number.isInteger(field.percent) &&
    field.percent >= 0 && field.percent <= 100 ? field.percent : null;
  let latest = null;
  let selectedScene = null;
  let detailsOpen = false;
  let settingsOpen = false;
  let noticeTimer;
  let resyncScope;
  let editingSlider = null;
  let controls = [];
  let controller;
  let running = false;
  let timer;
  let command = null;
  let commandStatus = '';
  let expired = false;
  let notice = 'Connecting to hub…';
  let rendered = '';

  function element(tag, style = '', text) {
    const node = document.createElement(tag);
    if (style) node.className = style;
    if (text !== undefined) node.textContent = text;
    return node;
  }
  function button(label, style = '', selected = false) {
    const node = element('button', style, label);
    node.type = 'button';
    node.disabled = true;
    if (selected) node.classList.add('selected');
    return node;
  }
  function segment(label, selected) {
    const node = button(label, '', selected);
    node.setAttribute('aria-pressed', String(selected));
    return node;
  }
  function spinner() {
    const node = element('span', 'spinner');
    node.setAttribute('aria-hidden', 'true');
    return node;
  }
  function loadingSlot(node, label = node.textContent) {
    if (!node.hasAttribute('aria-label')) node.setAttribute('aria-label', label);
    const slot = element('span', 'command-slot');
    slot.append(element('span', 'command-label', label), spinner());
    node.replaceChildren(slot);
  }
  function bind(node, intent, allowed, activate = submit, indicator = node) {
    node.disabled = !allowed;
    node.dataset.command = intent.key;
    controls.push([node, intent.key, indicator]);
    node.addEventListener('click', () => {
      if (!node.disabled && !command) activate(intent);
    });
  }
  function syncCommands() {
    for (const [node, key, indicator = node] of controls) {
      if (command) node.setAttribute('aria-disabled', 'true');
      else node.removeAttribute('aria-disabled');
      const mixedBusy = command?.key === 'master-brightness-mixed' &&
        (key === 'master-brighter' || key === 'master-dimmer');
      if (command?.key === key || mixedBusy) {
        node.setAttribute('aria-busy', 'true');
        indicator.setAttribute('aria-busy', 'true');
      } else {
        node.removeAttribute('aria-busy');
        indicator.removeAttribute('aria-busy');
      }
    }
  }
  function toggle(label, checked) {
    const node = button(undefined, 'availability');
    node.setAttribute('aria-label', checked === null ? `${label}: unknown` : label);
    if (checked !== null) {
      node.setAttribute('role', 'switch');
      node.setAttribute('aria-checked', String(checked));
    }
    node.append(element('span', `switch${checked === null ? ' unknown' : checked ? ' enabled' : ''}`));
    return node;
  }
  function lamp(lit = false) {
    const node = element('span', lit ? 'lamp-glyph lit' : 'lamp-glyph');
    node.append(icon('lamp'));
    return node;
  }
  function tempLabel(device) {
    if (device.temperature === null) return null;
    const {min, max} = device.nativeRanges.temperature;
    const native = device.estimate.temperature.native;
    if (native === min) return 'Warm';
    if (native === max) return 'Cool';
    if (native === Math.round((min + max) / 2)) return 'Neutral';
    return `${device.temperature}% temp`;
  }
  function byline(device) {
    if (device.enabled === null) return 'Availability unknown';
    if (!device.enabled) return 'Disabled';
    if (device.power === null) return 'Power unknown';
    if (device.power === 'off') return 'Powered off';
    if (device.mode === 'night') return 'Levels unavailable';
    const temp = tempLabel(device);
    if (device.brightness === null && temp === null) return 'Levels unknown';
    return `${device.brightness === null ? 'Unknown' : `${device.brightness}%`} · ${temp ?? 'Unknown'}`;
  }
  function deviceView(device, state, fresh) {
    // The state response is the latest published settings-and-estimates snapshot;
    // do not combine its estimates with the earlier catalog's enabled flags.
    const estimateRow = state?.devices.find(row => row.id === device.id);
    const enabled = fresh && state?.configuration === 'ok' && typeof estimateRow?.enabled === 'boolean'
      ? estimateRow.enabled : null;
    const power = enabled && device.capabilities.power ? estimate(estimateRow.power, ['on', 'off']) : null;
    const mode = power === 'on' ? estimate(estimateRow.mode, ['normal', 'night']) : null;
    return {...device, estimate: estimateRow, enabled, power, mode,
      brightness: mode === 'normal' && device.capabilities.relativeBrightness ? percent(estimateRow.brightness) : null,
      temperature: mode === 'normal' && device.capabilities.relativeTemperature ? percent(estimateRow.temperature) : null};
  }
  const normalize = (native, range) => Math.round(100 * (native - range.min) / (range.max - range.min));
  const nativeTarget = (percent, range) => range.min + Math.round(percent * (range.max - range.min) / 100);
  const normalLevel = (device, dimension) => device?.power === 'on' && device.mode === 'normal' &&
    device[dimension] !== null;
  const currentDevice = id => {
    const device = latest?.catalog.devices.find(entry => entry.id === id);
    return device && deviceView(device, latest.state, notice === '');
  };
  function levels(device, panel, ready) {
    const path = `devices/${encodeURIComponent(device.id)}`;
    const deviceIds = [device.id];
    if (device.capabilities.relativeBrightness) {
      const part = element('div', 'body-part');
      const row = element('div', 'range-row');
      const dim = button(undefined, 'step'), bright = button(undefined, 'step');
      dim.setAttribute('aria-label', `Dim ${device.name}`);
      bright.setAttribute('aria-label', `Brighten ${device.name}`);
      for (const [node, action] of [[dim, 'dimmer'], [bright, 'brighter']]) {
        const slot = element('span', 'command-slot');
        const glyph = icon(action === 'dimmer' ? 'minus' : 'plus');
        glyph.classList.add('command-label');
        slot.append(glyph, spinner());
        node.append(slot);
        bind(node, {key: `${device.id}-${action}`, path: `${path}/actions`, body: {action},
          deviceIds, label: node.getAttribute('aria-label'), success: `${device.name} · Brightness updated`,
          guard: () => normalLevel(currentDevice(device.id), 'brightness')},
        ready && normalLevel(device, 'brightness'));
      }
      const slider = device.brightness === null ? element('span', 'range-unknown') : element('input');
      if (device.brightness !== null) {
        slider.type = 'range';
        slider.disabled = !ready || !normalLevel(device, 'brightness');
        const range = device.nativeRanges.brightness;
        const original = device.estimate.brightness.native;
        Object.assign(slider, {...range, value: original});
        slider.style.setProperty('--p', `${device.brightness}%`);
        slider.setAttribute('aria-label', `${device.name} brightness`);
        const key = `${device.id}-brightness`;
        slider.dataset.command = key;
        controls.push([slider, key]);
        const reset = () => {
          slider.value = original;
          slider.style.setProperty('--p', `${device.brightness}%`);
        };
        slider.addEventListener('pointerdown', event => {
          if (command) event.preventDefault();
          else editingSlider = {slider, release};
        });
        const release = () => requestAnimationFrame(() => {
          if (editingSlider?.slider === slider) { editingSlider = null; reset(); render(); }
        });
        slider.addEventListener('lostpointercapture', release);
        slider.addEventListener('blur', release);
        slider.addEventListener('keydown', event => {
          if ((command || event.repeat) && ['ArrowLeft', 'ArrowRight', 'ArrowUp', 'ArrowDown', 'Home', 'End',
            'PageUp', 'PageDown'].includes(event.key)) event.preventDefault();
        });
        slider.addEventListener('input', () => {
          if (command) reset();
          else slider.style.setProperty('--p', `${normalize(slider.valueAsNumber, range)}%`);
        });
        slider.addEventListener('change', () => {
          const value = slider.valueAsNumber;
          if (editingSlider?.slider === slider) editingSlider = null;
          reset();
          const current = currentDevice(device.id);
          const native = current?.estimate?.brightness.native;
          if (value !== original && value !== native && !command && !slider.disabled &&
              normalLevel(current, 'brightness')) submit({
            key: `${device.id}-${value > native ? 'brighter' : 'dimmer'}`,
            path: `${path}/targets`, deviceIds, label: `${device.name} brightness`,
            success: `${device.name} · Brightness updated`,
            body: {dimension: 'brightness', percent: normalize(value, range)},
            guard: () => {
              const next = currentDevice(device.id);
              return normalLevel(next, 'brightness') && next.estimate.brightness.native === native;
            }
          });
          render();
        });
      }
      row.append(dim, slider, bright);
      part.append(element('span', 'level-label', 'Brightness'), row);
      panel.append(part);
    }
    if (device.capabilities.relativeTemperature) {
      const part = element('div', 'body-part');
      const choices = element('div', 'segmented');
      temperatures.forEach((name, index) => {
        const node = segment(name, tempLabel(device) === name);
        node.setAttribute('aria-label', `${device.name} temperature: ${name}`);
        loadingSlot(node);
        bind(node, {key: `${device.id}-temperature-${index}`, path: `${path}/targets`, deviceIds,
          label: `${device.name} temperature · ${name}`, success: `${device.name} · ${name}`,
          body: {dimension: 'temperature', percent: index * 50},
          guard: () => normalLevel(currentDevice(device.id), 'temperature')},
        ready && normalLevel(device, 'temperature'));
        choices.append(node);
      });
      part.append(element('span', 'level-label', 'Temperature'), choices);
      panel.append(part);
    }
    if (resyncEligible(device, 'full') || resyncEligible(device, 'brightness')) {
      const row = element('div', 'resync-row');
      const copy = element('div', 'resync-copy');
      const recovery = device.brightness === null || device.mode !== 'normal' ||
        (device.capabilities.relativeTemperature && device.temperature === null);
      copy.append(element('h3', '', 'Resync'),
        element('p', '', recovery ? 'Resync required' : 'Recalibrate lighting levels.'));
      row.append(copy, resyncButton(device.id, ready));
      panel.append(row);
    }
  }
  function card(device, ready) {
    const expanded = device.enabled === true && opened.has(device.id);
    const article = element('article', `light${expanded ? ' open' : ''}${device.enabled === false ? ' disabled' : ''}`);
    article.dataset.deviceId = device.id;
    const head = element('div', 'light-head');
    const label = element('span', 'header-text');
    label.append(element('span', 'device-name', device.name), element('span', 'device-meta', byline(device)));
    if (device.enabled !== true) {
      const summary = element('div', 'static-head');
      summary.append(lamp(), label);
      head.append(summary);
      article.append(head);
      return article;
    }
    const expand = button(undefined, 'expand-head');
    expand.disabled = false;
    expand.setAttribute('aria-expanded', String(expanded));
    const panel = element('div', 'body');
    panel.id = `details-${device.id}`;
    panel.hidden = !expanded;
    expand.setAttribute('aria-controls', panel.id);
    const arrow = element('span', 'chevron');
    arrow.append(icon(expanded ? 'up' : 'down'));
    expand.append(lamp(device.power === 'on'), label, arrow);
    expand.dataset.expand = device.id;
    expand.addEventListener('click', () => {
      const next = !opened.has(device.id);
      if (next) opened.add(device.id); else opened.delete(device.id);
      article.classList.toggle('open', next);
      panel.hidden = !next;
      expand.setAttribute('aria-expanded', String(next));
      arrow.replaceChildren(icon(next ? 'up' : 'down'));
    });
    head.append(expand);
    if (device.capabilities.power) {
      const action = device.power === 'on' ? 'off' : 'on';
      const power = button(device.power === 'on' ? 'On' : device.power === 'off' ? 'Off' : 'Turn on',
        'power', device.power === 'on');
      power.setAttribute('aria-label', `Turn ${action} ${device.name}${device.power ? ` (estimated ${device.power})` : ''}`);
      loadingSlot(power);
      bind(power, {key: device.id, path: `devices/${encodeURIComponent(device.id)}/actions`,
        body: {action}, deviceIds: [device.id], label: `${device.name} · Turn ${action}`,
        success: `${device.name} · ${action === 'on' ? 'On' : 'Off'}`}, ready);
      head.append(power);
    }
    levels(device, panel, ready);
    article.append(head, panel);
    return article;
  }
  function availability(device, ready) {
    const row = element('div', 'setting');
    row.dataset.deviceId = device.id;
    const info = element('div', 'info');
    const label = element('div');
    label.append(element('span', 'device-name', device.name),
      element('span', 'setting-state', device.enabled === null ? 'Unavailable' : device.enabled ? 'Enabled' : 'Disabled'));
    const indicator = lamp();
    indicator.classList.add('command-slot');
    indicator.firstChild.classList.add('command-label');
    indicator.append(spinner());
    info.append(indicator, label);
    const control = toggle(`${device.name} availability`, device.enabled);
    bind(control, {key: `enable-${device.id}`, path: `devices/${encodeURIComponent(device.id)}/enabled`,
      body: {enabled: !device.enabled}, label: `${device.enabled ? 'Disable' : 'Enable'} ${device.name}`,
      success: `${device.name} ${device.enabled ? 'disabled' : 'enabled'}`,
      settings: true}, ready && device.enabled !== null, submit, indicator);
    row.append(info, control);
    return row;
  }
  function renderScenes(scenes, devices, ready) {
    const tiles = scenes.map(scene => {
      const selected = scene.id === selectedScene?.id;
      const tile = button(scene.name, 'scene-activate', selected);
      tile.setAttribute('aria-label', scene.name);
      if (selected) tile.setAttribute('aria-describedby', 'scene-selected-label');
      const slot = element('span', 'scene-icon command-slot');
      const glyph = icon(scene.id);
      glyph.classList.add('command-label');
      slot.append(glyph, spinner());
      tile.prepend(slot);
      const members = scene.targets.map(target => target.deviceId);
      bind(tile, {key: `scene-${scene.id}`, path: `scenes/${encodeURIComponent(scene.id)}/activate`,
        body: {}, deviceIds: members, label: scene.name, scene: scene.id, success: `${scene.name} applied`},
      ready && devices.some(device => device.enabled === true && members.includes(device.id)));
      return tile;
    });
    get('scenes').replaceChildren(...tiles);
    renderDetails();
  }
  function renderDetails() {
    const details = get('scene-details');
    const scene = latest?.scenes.scenes.find(entry => entry.id === selectedScene?.id);
    const toggle = get('scene-toggle');
    toggle.hidden = !scene || settingsOpen;
    details.hidden = !scene || !detailsOpen;
    toggle.setAttribute('aria-expanded', String(!details.hidden));
    const list = get('scene-targets');
    list.replaceChildren();
    if (details.hidden) return;
    get('scene-title').textContent = scene.name;
    for (const target of scene.targets) {
      const device = currentDevice(target.deviceId);
      const excluded = device?.enabled === false;
      const row = element('li', `scene-target${excluded ? ' excluded' : ''}`);
      const label = element('span', 'header-text',
        `${device?.name ?? target.deviceId}${excluded ? ' (Disabled)' : ''}`);
      if (excluded) label.append(element('span', 'visually-hidden', ' · Excluded'));
      row.append(label, element('span', `target-value${target.power === 'off' ? ' off' : ''}`,
        target.power === 'off' ? 'Off' : `${target.brightnessPercent}%`));
      list.append(row);
    }
    placeDetails();
  }
  function placeDetails() {
    const panel = get('scene-details');
    if (panel.hidden) return;
    const anchor = get('scene-toggle').getBoundingClientRect();
    const below = window.innerHeight - anchor.bottom - 20;
    const above = anchor.top - 20;
    const natural = panel.scrollHeight + 2;
    const flip = below < natural && above > below;
    panel.style.maxHeight = `${Math.max(0, flip ? above : below)}px`;
    panel.style.left = `${Math.max(12, Math.min(anchor.right - panel.offsetWidth,
      document.documentElement.clientWidth - panel.offsetWidth - 12))}px`;
    panel.style.top = `${flip ? anchor.top - panel.offsetHeight - 8 : anchor.bottom + 8}px`;
  }
  function closeDetails(restore = false) {
    if (!detailsOpen) return;
    detailsOpen = false;
    renderDetails();
    if (restore) get(selectedScene && !settingsOpen ? 'scene-toggle' : 'scenes-heading').focus({preventScroll: true});
  }
  function clearScene() {
    const restore = get('scene-details').contains(document.activeElement) ||
      document.activeElement === get('scene-toggle');
    selectedScene = null;
    closeDetails(restore);
    get('scene-toggle').hidden = true;
  }
  function announce(message) {
    clearTimeout(noticeTimer);
    get('scene-notice').hidden = false;
    get('scene-message').textContent = message;
    noticeTimer = setTimeout(() => { get('scene-notice').hidden = true; }, 3000);
  }
  function resyncEligible(device, kind) {
    const valid = range => range && range.max > range.min && range.max - range.min <= 10;
    return device?.enabled === true && device.power === 'on' && device.capabilities.relativeBrightness &&
      valid(device.nativeRanges.brightness) && (kind === 'full'
        ? device.capabilities.relativeTemperature && valid(device.nativeRanges.temperature)
        : device.mode === 'normal');
  }
  function resyncIds(id, kind) {
    return (latest?.catalog.devices ?? []).filter(device =>
      (!id || id === device.id) && resyncEligible(currentDevice(device.id), kind)).map(device => device.id);
  }
  function resyncButton(id, ready) {
    const node = button(undefined, 'action');
    const slot = element('span', 'command-slot');
    const label = element('span', 'command-label');
    label.append(icon('refresh'), element('span', '', 'Resync'));
    slot.append(label, spinner());
    node.append(slot);
    node.setAttribute('aria-label', id ? `Resync ${currentDevice(id).name}` : 'Resync lights');
    if (get('resync-dialog').open && resyncScope?.key === (id ? `resync-${id}` : 'resync-all')) {
      node.classList.add('open');
    }
    bind(node, {key: id ? `resync-${id}` : 'resync-all', device: id}, ready &&
      (resyncIds(id, 'full').length > 0 || resyncIds(id, 'brightness').length > 0), openResync);
    return node;
  }
  function resyncOptions() {
    const dialog = get('resync-dialog');
    if (!dialog.open) return;
    const {device, boot} = resyncScope;
    const form = get('resync-form');
    const stable = boot === latest?.state.bootId && canSubmit() && !command;
    for (const option of form.elements.kind) option.disabled = !stable || !resyncIds(device, option.value).length;
    const count = stable ? resyncIds(device, form.elements.kind.value).length : 0;
    get('resync-confirm').disabled = count === 0;
    get('resync-summary').textContent = !stable ? ' Lighting state unavailable.' : device
      ? (count ? '' : form.elements.kind.value === 'brightness' ? ' Brightness only requires normal mode.' : ' Resync unavailable.')
      : ` (${count} ${count === 1 ? 'light' : 'lights'} included · ${latest.catalog.devices.length - count} excluded)`;
  }
  function openResync(intent) {
    if (!canSubmit() || !latest.state.bootId || get('resync-dialog').open) return;
    closeDetails();
    resyncScope = {...intent, boot: latest.state.bootId};
    get('resync-form').reset();
    get('resync-title').textContent = intent.device ? `Resync ${currentDevice(intent.device).name}` : 'Resync lights';
    const dialog = get('resync-dialog');
    const x = window.scrollX, y = window.scrollY;
    dialog.showModal();
    controls.find(([, key]) => key === intent.key)?.[0]?.classList.add('open');
    resyncOptions();
    get('resync-title').focus({preventScroll: true});
    if (window.scrollX !== x || window.scrollY !== y) window.scrollTo(x, y);
  }
  function sceneEvidence(id) {
    const scene = latest.scenes.scenes.find(entry => entry.id === id);
    const {state} = latest;
    if (!scene || !state.bootId || state.configuration !== 'ok') return null;
    let enabled = false;
    const evidence = [state.bootId];
    for (const target of scene.targets) {
      const device = currentDevice(target.deviceId);
      if (!device || device.enabled === null) return null;
      if (!device.enabled) { evidence.push(false); continue; }
      enabled = true;
      if (device.power !== target.power) return null;
      if (target.power === 'off') { evidence.push('off'); continue; }
      const temperature = temperatures.findIndex(name => name.toLowerCase() === state.temperaturePreference);
      if (!normalLevel(device, 'brightness') || !normalLevel(device, 'temperature') || temperature < 0 ||
          device.estimate.brightness.native !== nativeTarget(target.brightnessPercent, device.nativeRanges.brightness) ||
          device.estimate.temperature.native !== nativeTarget(temperature * 50, device.nativeRanges.temperature)) return null;
      evidence.push([device.estimate.brightness.native, device.estimate.temperature.native]);
    }
    return enabled ? JSON.stringify(evidence) : null;
  }
  function canSubmit(deviceIds, settings = false) {
    const queue = latest?.jobs.queue;
    return !expired && notice === '' && latest.state.configuration === 'ok' &&
      queue.workerReady && queue.idsAvailable && queue.networkAdmission && queue.pendingAvailable > 0 &&
      (settings || latest.state.devices.some(device => device.enabled === true && (!deviceIds || deviceIds.includes(device.id))));
  }
  function preferenceReady(index) {
    return latest.state.devices.every(row => {
      if (!row.enabled || estimate(row.power, ['on', 'off']) !== 'on') return true;
      const device = currentDevice(row.id);
      return normalLevel(device, 'temperature') &&
        (device.estimate.temperature.native === nativeTarget(index * 50, device.nativeRanges.temperature) ||
          normalLevel(device, 'brightness'));
    });
  }
  function brightnessKnown(device) {
    const native = device?.estimate?.brightness?.native;
    const range = device?.nativeRanges?.brightness;
    return Number.isInteger(native) && range && native >= range.min && native <= range.max;
  }
  function brightnessEligible(device) {
    return device?.enabled === true && device.power === 'on' && device.mode === 'normal' &&
      device.capabilities.relativeBrightness && device.brightness !== null && brightnessKnown(device);
  }
  function brightnessBlocked() {
    return (latest?.catalog.devices ?? []).some(entry => {
      const device = currentDevice(entry.id);
      return device?.enabled === true && device.power === 'on' && !brightnessEligible(device);
    });
  }
  function brightnessIds() {
    return (latest?.catalog.devices ?? []).filter(entry => brightnessEligible(currentDevice(entry.id)))
      .map(entry => entry.id);
  }
  function canStepBrightness(device, action) {
    if (!brightnessEligible(device)) return false;
    const native = device.estimate.brightness.native;
    const {min, max} = device.nativeRanges.brightness;
    return action === 'brighter' ? native < max : native > min;
  }
  function brightnessStepIds(action) {
    return brightnessIds().filter(id => canStepBrightness(currentDevice(id), action));
  }
  function masterBrightnessView() {
    const ids = brightnessIds();
    const percents = ids.map(id => currentDevice(id).brightness);
    const mixed = percents.length > 1 && percents.some(value => value !== percents[0]);
    const display = !percents.length ? null : mixed
      ? Math.round(percents.reduce((sum, value) => sum + value, 0) / percents.length) : percents[0];
    return {ids, mixed, display, blocked: brightnessBlocked()};
  }
  function masterBrightnessUnchanged(percent, ids) {
    return ids.every(id => {
      const device = currentDevice(id);
      return device.estimate.brightness.native === nativeTarget(percent, device.nativeRanges.brightness);
    });
  }
  function renderMasterBrightness(ready) {
    const view = masterBrightnessView();
    const allowed = ready && !view.blocked && view.ids.length > 0;
    get('master-brightness-state').hidden = !view.mixed;
    const dim = button(undefined, 'step'), bright = button(undefined, 'step');
    dim.setAttribute('aria-label', 'Dim included lights');
    bright.setAttribute('aria-label', 'Brighten included lights');
    for (const [node, action] of [[dim, 'dimmer'], [bright, 'brighter']]) {
      const slot = element('span', 'command-slot');
      const glyph = icon(action === 'dimmer' ? 'minus' : 'plus');
      glyph.classList.add('command-label');
      slot.append(glyph, spinner());
      node.append(slot);
      const ids = brightnessStepIds(action);
      bind(node, {key: `master-${action}`, deviceIds: ids, action, label: node.getAttribute('aria-label'),
        success: 'Brightness updated',
        guard: () => !brightnessBlocked() && ids.every(id => brightnessEligible(currentDevice(id)))},
      allowed && ids.length > 0, intent => submit({...intent, sequence: {ids: intent.deviceIds.slice(),
        action: intent.action, boot: latest.state.bootId, completed: 0, sent: 0, checkedAt: 0}}));
    }
    const slider = view.display === null ? element('span', 'range-unknown') : element('input');
    if (view.display !== null) {
      slider.type = 'range';
      slider.min = 0;
      slider.max = 100;
      slider.step = 1;
      slider.value = view.display;
      slider.disabled = !allowed;
      slider.style.setProperty('--p', `${view.display}%`);
      slider.setAttribute('aria-label', view.mixed ? 'Master brightness, mixed' : 'Master brightness');
      if (view.mixed) slider.setAttribute('aria-valuetext', `Mixed, slider at ${view.display}%`);
      slider.dataset.command = 'master-brightness';
      controls.push([slider, 'master-brightness']);
      const reset = () => {
        slider.value = view.display;
        slider.style.setProperty('--p', `${view.display}%`);
      };
      slider.addEventListener('pointerdown', event => {
        if (command) event.preventDefault();
        else editingSlider = {slider, release};
      });
      const release = () => requestAnimationFrame(() => {
        if (editingSlider?.slider === slider) { editingSlider = null; reset(); render(); }
      });
      slider.addEventListener('lostpointercapture', release);
      slider.addEventListener('blur', release);
      slider.addEventListener('keydown', event => {
        if ((command || event.repeat) && ['ArrowLeft', 'ArrowRight', 'ArrowUp', 'ArrowDown', 'Home', 'End',
          'PageUp', 'PageDown'].includes(event.key)) event.preventDefault();
      });
      slider.addEventListener('input', () => {
        if (command) reset();
        else slider.style.setProperty('--p', `${slider.valueAsNumber}%`);
      });
      slider.addEventListener('change', () => {
        const percent = slider.valueAsNumber;
        if (editingSlider?.slider === slider) editingSlider = null;
        reset();
        const current = masterBrightnessView();
        if (!command && !slider.disabled && !current.blocked && current.ids.length &&
            !masterBrightnessUnchanged(percent, current.ids)) {
          const key = current.mixed ? 'master-brightness-mixed' :
            percent > current.display ? 'master-brighter' : 'master-dimmer';
          submit({key, path: 'targets', deviceIds: current.ids, label: 'Master brightness',
            success: 'Brightness updated', body: {dimension: 'brightness', percent, deviceIds: current.ids},
            guard: () => !brightnessBlocked() && current.ids.every(id => brightnessEligible(currentDevice(id)))});
        }
        render();
      });
    }
    get('master-brightness').replaceChildren(dim, slider, bright);
  }
  function render() {
    const {catalog, state, scenes} = latest ?? {};
    const fresh = notice === '';
    const configuration = fresh ? state.configuration : 'unavailable';
    const devices = (catalog?.devices ?? []).map(device => deviceView(device, state, fresh));
    const enabled = devices.filter(device => device.enabled === true);
    const on = enabled.filter(device => device.power === 'on').length;
    const unknown = enabled.filter(device => device.power === null).length;
    const count = configuration !== 'ok' ? (fresh && configuration === 'fault' ? 'Configuration fault' :
      !latest && notice === 'Connecting to hub…' ? 'Loading lights…' : 'Light settings unavailable') :
      enabled.length ? `Estimated: ${on} on · ${enabled.length - on - unknown} off · ${unknown} unknown` :
      'No enabled lights';
    const master = target => enabled.length > 0 && enabled.every(device => device.power === target);
    const queue = fresh ? latest.jobs.queue : null;
    const observedJobs = fresh ? latest.jobs.jobs : [];
    const pending = observedJobs.filter(job => job.status === 'pending').length;
    const queueText = queue?.workerReady
      ? `${queue.pendingAvailable} of ${queue.pendingCapacity} queue slots free${pending ? ` · ${pending} HTTP queued` : ''}${state.active ? ' · Lighting job running' : ''}`
      : '';
    const hub = notice || (configuration === 'fault' ? 'Configuration fault · Lighting unavailable' :
      configuration !== 'ok' ? 'Light settings unavailable' :
      !queue.workerReady ? 'Lighting worker unavailable' :
      !queue.idsAvailable || !queue.networkAdmission ? 'Lighting submissions unavailable' :
      !queue.pendingAvailable ? 'Lighting queue full' : 'Hub connected');
    if (get('connection').textContent !== hub) get('connection').textContent = hub;
    get('queue').textContent = queueText;
    if (get('command-status').textContent !== commandStatus) get('command-status').textContent = commandStatus;
    get('initial').hidden = Boolean(latest);
    get('initial-spinner').hidden = Boolean(latest) || notice !== 'Connecting to hub…';
    get('initial-status').textContent = expired ? notice : notice === 'Connecting to hub…'
      ? 'Loading dashboard…' : 'Dashboard unavailable. Retrying…';
    get('retry').hidden = Boolean(latest) || expired || notice === 'Connecting to hub…';
    get('view-toggle').disabled = !latest;
    get('dashboard').hidden = !latest || settingsOpen;
    get('settings').hidden = !latest || !settingsOpen;
    syncCommands();
    resyncOptions();
    if (!latest || editingSlider) return;
    const ready = canSubmit();
    const settingsReady = canSubmit(null, true);
    const viewKey = JSON.stringify([settingsOpen, devices.map(({estimate, ...row}) => ({...row,
      brightnessNative: row.brightness === null ? null : estimate.brightness.native,
      temperatureNative: row.temperature === null ? null : estimate.temperature.native})),
      scenes, configuration, fresh ? state.temperaturePreference : null, count, ready, settingsReady, selectedScene?.id]);
    if (viewKey === rendered) return;
    rendered = viewKey;
    const focus = document.activeElement?.dataset;
    const x = window.scrollX, y = window.scrollY;
    controls = [];
    for (const device of devices) if (device.enabled === false) opened.delete(device.id);
    get('light-count').textContent = count;
    get('global-resync').replaceChildren(resyncButton(null, ready));
    get('master').replaceChildren(...['on', 'off'].map(power => {
      const node = segment(`All ${power}`, master(power));
      loadingSlot(node);
      bind(node, {key: `all-${power}`, path: 'master/power', body: {power}, label: `All ${power}`,
        success: `All lights · ${power === 'on' ? 'On' : 'Off'}`}, ready);
      return node;
    }));
    get('preference').replaceChildren(...temperatures.map((name, index) => {
      const preference = name.toLowerCase();
      const node = segment(name, configuration === 'ok' && state.temperaturePreference === preference);
      node.setAttribute('aria-label', `Temperature preference: ${name}`);
      loadingSlot(node);
      bind(node, {key: `preference-${index}`, path: 'temperature-preference', body: {preference},
        label: `Temperature preference · ${name}`, success: 'Temperature preference updated',
        settings: true, guard: () => preferenceReady(index)},
      settingsReady && preferenceReady(index));
      return node;
    }));
    renderMasterBrightness(ready);
    get('preference-hint').hidden = !settingsReady ||
      (temperatures.every((_, index) => preferenceReady(index)) && !brightnessBlocked());
    get('lights').replaceChildren(...devices.map(device => card(device, ready)));
    get('availability').replaceChildren(...devices.map(device => availability(device, settingsReady)));
    renderScenes(scenes?.scenes ?? [], devices, ready);
    syncCommands();
    if (focus?.expand) {
      const next = Array.from(get('lights').querySelectorAll('[data-expand]')).find(node => node.dataset.expand === focus.expand);
      (next && !next.disabled ? next : get('lights-heading')).focus({preventScroll: true});
    } else if (focus?.command) {
      const next = controls.find(([, key]) => key === focus.command)?.[0];
      (next && !next.disabled ? next : get(settingsOpen ? 'settings-heading' : 'lights-heading')).focus({preventScroll: true});
    }
    if (window.scrollX !== x || window.scrollY !== y) window.scrollTo(x, y);
  }

  const nav = get('view-toggle');
  window.addEventListener('pointerup', () => editingSlider?.release());
  window.addEventListener('pointercancel', () => editingSlider?.release());
  nav.replaceChildren(icon('settings'));
  nav.addEventListener('click', () => {
    closeDetails();
    settingsOpen = !settingsOpen;
    nav.replaceChildren(icon(settingsOpen ? 'back' : 'settings'));
    nav.setAttribute('aria-label', settingsOpen ? 'Back to dashboard' : 'Settings');
    render();
    get(settingsOpen ? 'settings-heading' : 'dashboard-heading').focus({preventScroll: true});
  });
  get('scene-toggle').prepend(icon('info'));
  get('scene-toggle').addEventListener('click', () => {
    if (detailsOpen) { closeDetails(true); return; }
    detailsOpen = true;
    renderDetails();
    get('scene-close').focus({preventScroll: true});
  });
  get('scene-close').append(icon('close'));
  get('scene-close').addEventListener('click', () => closeDetails(true));
  document.addEventListener('pointerdown', event => {
    if (!get('scene-details').contains(event.target) && !get('scene-toggle').contains(event.target)) {
      closeDetails(get('scene-details').contains(document.activeElement));
    }
  });
  document.addEventListener('keydown', event => {
    if (event.key === 'Escape' && detailsOpen) { event.preventDefault(); closeDetails(true); }
  });
  window.addEventListener('scroll', placeDetails, {passive: true});
  window.addEventListener('resize', placeDetails);
  const dialog = get('resync-dialog');
  const form = get('resync-form');
  get('resync-close').append(icon('close'));
  for (const id of ['resync-cancel', 'resync-close']) get(id).addEventListener('click', () => dialog.close());
  dialog.addEventListener('keydown', event => {
    if (event.key === 'Escape') { event.preventDefault(); dialog.close(); }
  });
  let backdropDown;
  const outsideDialog = event => {
    const bounds = dialog.getBoundingClientRect();
    return event.target === dialog && (event.clientX < bounds.left || event.clientX > bounds.right ||
      event.clientY < bounds.top || event.clientY > bounds.bottom);
  };
  dialog.addEventListener('pointerdown', event => { backdropDown = outsideDialog(event); });
  dialog.addEventListener('click', event => { if (backdropDown && outsideDialog(event)) dialog.close(); });
  dialog.addEventListener('close', () => {
    if (dialog.open || expired) return;
    const origin = controls.find(([, key]) => key === resyncScope?.key)?.[0];
    origin?.classList.remove('open');
    (origin && !origin.disabled ? origin : get('dashboard-heading')).focus({preventScroll: true});
  });
  form.addEventListener('change', resyncOptions);
  form.addEventListener('submit', event => {
    event.preventDefault();
    if (!dialog.open || command) return;
    resyncOptions();
    if (get('resync-confirm').disabled) return;
    const {device, boot, key} = resyncScope;
    const kind = form.elements.kind.value;
    const ids = resyncIds(device, kind);
    dialog.close();
    submit({key, device, deviceIds: ids, label: get('resync-title').textContent,
      resync: {ids, kind, boot, completed: 0, checkedAt: 0}});
  });
  get('retry').addEventListener('click', () => {
    if (running || latest) return;
    notice = 'Connecting to hub…';
    render();
    poll();
  });
  get('dismiss').addEventListener('click', () => {
    get('warning').hidden = true;
    get(settingsOpen ? 'settings-heading' : 'dashboard-heading').focus({preventScroll: true});
  });
  const logoutButton = get('logout');
  // Pause the dashboard while the unchanged auth script handles sign-out.
  logoutButton.addEventListener('click', () => controller?.abort(), {capture: true});

  async function request(endpoint, operation = {}) {
    const active = controller;
    if (active.signal.aborted) throw new Error('Request aborted');
    const deadline = setTimeout(() => active.abort(), 4500);
    try {
      const response = await fetch(`/api/v1/${endpoint}`, {
        method: 'GET', cache: 'no-store', credentials: 'same-origin', redirect: 'error',
        signal: active.signal, ...operation
      });
      if (response.status === 401) {
        expired = true;
        latest = null;
        command = null;
        commandStatus = '';
        opened.clear();
        clearScene();
        if (dialog.open) dialog.close();
        controls = [];
        for (const id of ['global-resync', 'master', 'preference', 'master-brightness', 'scenes', 'scene-targets', 'lights', 'availability']) {
          get(id).replaceChildren();
        }
        get('master-brightness-state').hidden = true;
        get('warning').hidden = true;
        notice = 'Session expired · Returning to sign-in…';
        render();
        location.replace('/');
        throw new Error('Session expired');
      }
      const body = await response.json();
      if (active.signal.aborted) throw new Error('Request aborted');
      return {status: response.status, ok: response.ok, body};
    } finally { clearTimeout(deadline); }
  }
  async function read(endpoint) {
    const response = await request(endpoint);
    if (!response.ok) throw new Error('Read failed');
    return response.body;
  }
  function submit(intent) {
    if (command || logoutButton.disabled || !canSubmit(intent.deviceIds, intent.settings) ||
        (intent.guard && !intent.guard())) return;
    command = {...intent};
    commandStatus = `${intent.label} · Submitting…`;
    render();
    poll();
  }
  function finish(message) {
    command.done = true;
    if (message) command.ok = false;
    commandStatus = message ? '' : `${command.label} · Refreshing state…`;
    if (message) {
      get('warning').hidden = false;
      const batch = command.resync ?? command.sequence;
      const progress = batch ? `${batch.completed} of ${batch.ids.length} completed · ` : '';
      get('warning-message').textContent = `${command.label} · ${progress}${message}`;
    }
  }
  async function admit() {
    if (command.resync) {
      const {ids, kind, boot, completed} = command.resync;
      const id = ids[completed];
      if (Date.now() - command.resync.checkedAt > 8000 || latest.state.bootId !== boot ||
          !resyncEligible(currentDevice(id), kind) ||
          !canSubmit([id])) {
        finish('Hub state changed · Remaining lights not submitted.');
        return;
      }
      command.path = `devices/${encodeURIComponent(id)}/calibrations`;
      command.body = {kind};
    }
    if (command.sequence) {
      const batch = command.sequence;
      if (Date.now() - batch.checkedAt > 8000 || latest.state.bootId !== batch.boot || brightnessBlocked()) {
        finish('Hub state changed · Remaining lights not submitted.');
        return;
      }
      while (batch.completed < batch.ids.length) {
        const id = batch.ids[batch.completed];
        const device = currentDevice(id);
        if (!brightnessEligible(device) || !canSubmit([id])) {
          finish('Hub state changed · Remaining lights not submitted.');
          return;
        }
        if (!canStepBrightness(device, batch.action)) {
          batch.completed++;
          continue;
        }
        command.path = `devices/${encodeURIComponent(id)}/actions`;
        command.body = {action: batch.action};
        command.deviceIds = [id];
        break;
      }
      if (batch.completed === batch.ids.length) {
        command.ok = batch.sent > 0;
        finish();
        return;
      }
    }
    if (!canSubmit(command.deviceIds, command.settings) || (command.guard && !command.guard())) {
      finish('Not submitted: lighting prerequisites or queue availability changed.');
      return;
    }
    let posted = false;
    try {
      const {csrfToken} = await read('session');
      if (!/^[0-9a-f]{64}$/.test(csrfToken)) throw new Error('Invalid session response');
      // getRandomValues is available on the trusted LAN's HTTP origin.
      const bytes = crypto.getRandomValues(new Uint8Array(16));
      if (!bytes.some(Boolean) || controller.signal.aborted) throw new Error('Submission not prepared');
      const key = Array.from(bytes, byte => byte.toString(16).padStart(2, '0')).join('');
      posted = true;
      const response = await request(command.path, {
        method: 'POST', headers: {'Content-Type': 'application/json', 'X-CSRF-Token': csrfToken,
          'Idempotency-Key': key}, body: JSON.stringify(command.body)
      });
      if (response.ok && /^(?!0{16}-)[0-9a-f]{16}-(?!0{8}$)[0-9a-f]{8}$/.test(response.body.id)) {
        const boot = command.resync?.boot ?? command.sequence?.boot;
        if (boot && !response.body.id.startsWith(`${boot}-`)) {
          finish('Hub restarted · Outcome unknown · Not retried.');
          return;
        }
        command.id = response.body.id;
        commandStatus = `${command.label} · Queued`;
        render();
        return;
      }
      const code = response.body?.error?.code;
      if (response.status === 503 && code === 'queue_full') finish('Queue full · Not submitted.');
      else if (response.status === 503 && ['worker_unavailable', 'request_ids_unavailable'].includes(code)) {
        finish('Lighting unavailable · Not submitted.');
      } else if ([400, 403, 409, 413, 415, 429].includes(response.status) && typeof code === 'string') {
        finish('Submission rejected by the hub.');
      } else throw new Error('Admission uncertain');
    } catch (error) {
      if (!expired) finish(posted ? 'Submission outcome unknown · Not retried.' : 'Could not prepare request · Not sent.');
      throw error;
    }
  }
  async function followJob() {
    const response = await request(`jobs/${command.id}`);
    if (response.status === 404 || response.status === 410) {
      clearScene();
      finish(`Job ${response.status === 410 ? 'expired' : 'unavailable'} · Outcome unknown · Not retried.`);
      return;
    }
    const {id, status, result} = response.body;
    if (!response.ok || id !== command.id) throw new Error('Job status unavailable');
    if (status === 'pending' || status === 'executing') {
      commandStatus = `${command.label} · ${status === 'pending' ? 'Queued' : 'Executing…'}`;
      render();
      return;
    }
    if (!['completed', 'failed'].includes(status) || !Array.isArray(result?.devices)) {
      throw new Error('Job status unavailable');
    }
    const allDisabled = result.devices.length > 0 &&
      result.devices.every(device => ['device_disabled', 'disabled'].includes(device.status));
    const uncertain = result.devices.some(device =>
      device.radioOutcome === 'uncertain' || device.execution?.radioOutcome === 'uncertain');
    if (uncertain) { clearScene(); finish('Transmission uncertain · Not retried.'); }
    else if (result.status === 'configuration_fault') finish('Configuration fault · Request blocked.');
    else if (result.status === 'device_disabled') finish('Light disabled · Request blocked.');
    else if (result.status === 'storage_ambiguous') finish('Availability save is uncertain · Not retried.');
    else if (result.status === 'storage_unchanged') finish('Availability was not saved.');
    else if (result.status === 'preflight_rejected' || result.status === 'rejected') {
      finish('Required lighting estimates or capabilities are unavailable · Request blocked.');
    }
    else if (status === 'failed') finish('Job failed or was interrupted · Some lights may have changed.');
    else if (allDisabled && !command.settings) finish('No lamps addressed · Disabled targets excluded.');
    else {
      if (command.scene) {
        command.appliedScene = command.scene;
        command.disabledTargets = result.devices.filter(device => device.status === 'disabled').map(device => device.deviceId);
      }
      const idle = ['already_at_target', 'no_op'];
      command.ok = !idle.includes(result.status) &&
        !(result.devices.length > 0 && result.devices.every(device => idle.includes(device.status)));
      if (command.resync) {
        const batch = command.resync;
        if (!result.devices.some(device => device.deviceId === batch.ids[batch.completed] &&
            device.status === 'completed')) {
          finish('Resync not confirmed by the job result.');
          return;
        }
        batch.completed++;
        if (batch.interrupted) { finish('Connection interrupted · Remaining lights not submitted.'); return; }
        batch.advance = true;
      }
      if (command.sequence) {
        const batch = command.sequence;
        if (command.ok) batch.sent++;
        batch.completed++;
        if (batch.interrupted) { finish('Connection interrupted · Remaining lights not submitted.'); return; }
        batch.advance = true;
      }
      finish();
    }
  }
  async function poll() {
    if (running || expired) return;
    clearTimeout(timer);
    running = true;
    try {
      if (logoutButton.disabled || (document.hidden && !command?.id)) return;
      controller = new AbortController();
      if (command && !command.done && !command.id && (!command.resync || command.resync.checkedAt) &&
          (!command.sequence || command.sequence.checkedAt)) await admit();
      if (command?.id && !command.done) await followJob();
      // A terminal result is read before /state so the snapshot includes that completion.
      const health = await read('health');
      if (health.status !== 'ok') throw new Error('Hub unavailable');
      const state = await read('state');
      const checkedAt = Date.now();
      const reload = !latest || notice !== '' || state.bootId !== latest.state.bootId;
      const catalog = reload ? await read('devices') : latest.catalog;
      const scenes = reload ? await read('scenes') : latest.scenes;
      const jobs = await read('jobs');
      latest = {catalog, state, scenes, jobs};
      notice = '';
      if (selectedScene && sceneEvidence(selectedScene.id) !== selectedScene.evidence) clearScene();
      if (command?.resync || command?.sequence) {
        const batch = command.resync ?? command.sequence;
        if (state.bootId !== batch.boot && (!command.done || batch.advance)) {
          batch.advance = false;
          finish('Hub restarted · Remaining lights not submitted.');
        } else if (batch.advance && batch.completed < batch.ids.length) {
          batch.advance = false;
          command.done = false;
          command.id = null;
        }
        batch.checkedAt = checkedAt;
      }
      if (command?.done) {
        if (command.ok) {
          if (command.resync?.advance) {
            const count = command.resync.completed;
            announce(command.device ? `${currentDevice(command.device)?.name ?? 'Light'} resynced` :
              `${count} ${count === 1 ? 'light' : 'lights'} resynced`);
          } else if (command.success) announce(command.success);
        }
        if (command.appliedScene && state.bootId === command.id.slice(0, 16)) {
          clearScene();
          const targets = scenes.scenes.find(scene => scene.id === command.appliedScene)?.targets;
          const sameAvailability = targets?.every(target => {
            const enabled = currentDevice(target.deviceId)?.enabled;
            return enabled === !command.disabledTargets.includes(target.deviceId);
          });
          const evidence = sameAvailability ? sceneEvidence(command.appliedScene) : null;
          if (evidence) {
            selectedScene = {id: command.appliedScene, evidence};
          }
        }
        command = null;
        commandStatus = '';
      }
      render();
    } catch {
      if (!expired) {
        if (command?.resync || command?.sequence) {
          const batch = command.resync ?? command.sequence;
          batch.advance = false;
          if (command.id && !command.done) {
            batch.interrupted = true;
            get('warning').hidden = false;
            get('warning-message').textContent = `${command.label} · Connection interrupted · Remaining lights will not be submitted.`;
          } else if (!command.done) finish('Lighting state unavailable · Remaining lights not submitted.');
          else if (batch.completed) finish('Lighting state unavailable · Remaining lights not submitted.');
        }
        clearScene();
        if (command?.id && !command.done) commandStatus = `${command.label} · Job status unavailable · Checking again…`;
        notice = 'Hub unavailable · Retrying…';
        render();
      }
    } finally {
      controller = undefined;
      running = false;
      if (!expired) {
        const delay = logoutButton.disabled || (document.hidden && !command?.id) || notice ? 8000 :
          command ? (command.id ? 1200 : 0) : 8000;
        timer = setTimeout(poll, delay);
      }
    }
  }
  render();
  poll();
})();
)JS";

}  // namespace web
}  // namespace wavora
