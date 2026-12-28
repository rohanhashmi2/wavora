#pragma once

namespace wavora {
namespace web {

// Dashboard styling follows the approved reference; the auth pages retain
// their existing markup and CSS. Inline CSS is permitted by the page CSP.
constexpr char kDashboardPage[] = R"HTML(<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Wavora</title>
<style>
:root{color-scheme:dark;--bg:#171716;--surface:#242423;--field:#1d1d1c;--stroke:#3b3b37;--fg:#f3f0e9;--muted:#b0afa7;--amber:#e5b575;--ambertext:#251b10;--amberwash:#363026;--track:#494742;--open-stroke:#62513a;--disabled-stroke:#333330;--switch-off:#55534e;--canvas:#111110;--control:44px}
*{box-sizing:border-box}
body{margin:0;padding:14px;background:var(--canvas);color:var(--fg);font:14px/1.45 -apple-system,BlinkMacSystemFont,"Segoe UI",sans-serif}
[hidden]{display:none!important}
.app{background:var(--bg);border-radius:12px;overflow:clip;margin:auto;max-width:1024px;min-height:calc(100vh - 28px);min-height:calc(100dvh - 28px);container-type:inline-size;display:flex;flex-direction:column;overflow-anchor:none}
button{font:inherit;line-height:1.2;min-height:var(--control);padding:9px 12px;border:1px solid var(--stroke);border-radius:9px;color:var(--fg);background:var(--field);display:inline-flex;align-items:center;justify-content:center;gap:7px}
button:hover:not(:disabled):not([aria-disabled=true]){border-color:var(--amber)}
button:disabled,button[aria-disabled=true]{opacity:.55}
button:not(:disabled):not([aria-disabled=true]),.expand-head,.availability:not(:disabled):not([aria-disabled=true]){cursor:pointer}
button:disabled,button[aria-disabled=true],input[type=range]:disabled,input[type=range][aria-disabled=true]{cursor:not-allowed}
input[type=range]:not(:disabled):not([aria-disabled=true]){cursor:grab}
input[type=range]:not(:disabled):not([aria-disabled=true]):active{cursor:grabbing}
:focus-visible{outline:2px solid var(--amber);outline-offset:3px}
.selected{background:var(--amber);color:var(--ambertext);border-color:var(--amber);font-weight:600}
button.selected:disabled,button.selected[aria-disabled=true],button[aria-busy=true]{opacity:1}
svg{width:18px;height:18px;flex:none}
.icon-button{width:var(--control);padding:0;flex:none}
h1,h2,h3,p{margin:0}
.top{display:flex;align-items:center;justify-content:space-between;gap:12px;padding:18px 24px;border-bottom:1px solid var(--stroke)}
.brand{font-size:25px;letter-spacing:-1px;font-weight:650;line-height:1.1;color:var(--amber)}
.tagline{color:var(--muted);font-size:12px;margin-top:4px}
.nav-actions{display:flex;gap:8px}
.content{padding:24px;width:100%;max-width:1000px;margin:0 auto;flex:1;display:flex;flex-direction:column;gap:24px}
.view{display:grid;gap:24px}
.section-heading{display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap;min-width:0}
.section-heading h2{font-size:22px;line-height:1.2;font-weight:625;letter-spacing:-.45px}
.section-heading p{font-size:13px;line-height:1.4;color:var(--muted);margin-top:3px}
.page-heading{flex-wrap:nowrap}
.page-heading>div{min-width:0}
.page-heading h2{font-size:26px;letter-spacing:-.7px}
.section{display:grid;gap:12px}
.master{background:var(--surface);border:1px solid var(--stroke);border-radius:12px;padding:17px;display:grid;grid-template-columns:1fr 1fr;gap:16px}
.master h3{font-size:15px;font-weight:600;margin:0 0 10px}
.master .part+.part{padding-left:16px;border-left:1px solid var(--stroke)}
.master-brightness{grid-column:1/-1;padding-top:16px;border-top:1px solid var(--stroke);min-width:0}
.master-brightness h3{display:flex;align-items:baseline;gap:8px}
.mixed-label{font-size:12px;font-weight:550;color:var(--muted)}
.master-hint{grid-column:1/-1;display:flex;align-items:center;gap:8px;margin:0;padding-top:12px;border-top:1px solid var(--stroke);color:var(--muted);font-size:12px;text-align:left}
.master-hint svg{width:16px;height:16px;color:var(--amber)}
.segmented{display:flex;gap:5px;min-width:0}
.segmented button{flex:1;min-width:0;white-space:nowrap;padding:9px 6px}
.scenes{display:grid;grid-template-columns:repeat(6,minmax(0,1fr));gap:8px}
.scene-activate{min-height:88px;min-width:0;flex-direction:column;gap:7px;background:var(--surface);border-radius:12px;font-size:13px;padding:12px 3px;overflow-wrap:anywhere}
.scene-activate svg{color:var(--amber);height:21px;width:21px}
.scene-activate.selected{background:var(--amber)}
.scene-activate.selected svg{color:var(--ambertext)}
.scene-icon{width:21px;height:21px;display:grid;place-items:center}
.overlay-panel{padding:14px;border:1px solid var(--stroke);border-radius:12px;background:var(--surface);color:var(--fg);box-shadow:0 12px 32px #0006}
#scene-details{position:fixed;z-index:3;inset:auto;margin:0;width:min(320px,calc(100vw - 24px));overflow:auto;overscroll-behavior:contain}
.panel-heading{display:flex;align-items:center;justify-content:space-between;gap:8px}
.panel-heading h2{font-size:18px;line-height:1.2;overflow-wrap:anywhere}
.panel-heading .icon-button{background:transparent;border-color:transparent;color:var(--muted)}
.scene-targets{list-style:none;padding:0;margin:0}
.scene-target{display:flex;align-items:center;gap:8px;padding:8px 0;border-top:1px solid var(--stroke)}
.scene-target .header-text{overflow-wrap:anywhere}
.scene-target .target-value{text-align:right;font-variant-numeric:tabular-nums;color:var(--amber)}
.scene-target .off,.scene-target.excluded,.scene-target.excluded .target-value{color:var(--muted)}
.action,#scene-toggle{width:100px;height:var(--control);min-height:var(--control);padding:9px 12px;border-radius:9px;font-size:14px;background:var(--field);color:var(--fg);border-color:var(--stroke)}
.action:hover:not(:disabled):not([aria-disabled=true]),#scene-toggle:hover:not(:disabled):not([aria-disabled=true]){border-color:var(--amber)}
.action.open,#scene-toggle[aria-expanded=true]{border-color:var(--amber);color:var(--amber);background:var(--field)}
#resync-dialog{width:min(460px,calc(100vw - 24px));max-height:calc(100dvh - 24px);overflow:auto;padding:24px}
#resync-title{font-size:22px;line-height:1.2;font-weight:625;letter-spacing:-.45px}
#resync-title:focus{outline:none}
#resync-dialog::backdrop{background:#0009}
#resync-dialog form{display:grid;gap:24px}
#resync-dialog fieldset{margin:0;padding:0;border:0;display:grid;gap:0}
#resync-description{font-size:13px;line-height:1.4;color:var(--muted)}
#resync-dialog label{display:flex;align-items:center;gap:8px;min-height:32px;font-size:15px;cursor:pointer}
#resync-dialog input{accent-color:var(--amber);margin:0;width:18px;height:18px;cursor:pointer}
#resync-dialog label:has(input:disabled),#resync-dialog input:disabled{cursor:not-allowed}
.modal-actions{display:grid;grid-template-columns:1fr 1fr;gap:8px}
html:has(#resync-dialog[open]){overflow:hidden}
.lights,.settings-list{display:grid;gap:10px;min-width:0}
.light{background:var(--surface);border:1px solid var(--stroke);border-radius:13px;padding:0 15px;overflow:hidden}
.light.open{border-color:var(--open-stroke)}
.light.disabled{background:var(--field);border-color:var(--disabled-stroke)}
.light .static-head{color:var(--muted)}
.light.disabled .lamp-glyph{opacity:.55;background:var(--surface)}
.light-head{display:flex;align-items:center;gap:10px;padding:12px 0}
.expand-head,.static-head{border:0;border-radius:7px;background:transparent;padding:0;flex:1;min-width:0;justify-content:flex-start;text-align:left;gap:12px;min-height:48px}
.static-head{display:flex;align-items:center}
.lamp-glyph{width:var(--control);height:var(--control);display:grid;place-items:center;border-radius:11px;background:var(--field);color:var(--muted);flex:none}
.lamp-glyph.lit{background:var(--amberwash);color:var(--amber)}
.lamp-glyph svg{width:23px;height:23px}
.device-name{font-weight:600;font-size:16px;display:block;line-height:1.25;overflow-wrap:anywhere}
.device-meta,.setting-state{display:block;color:var(--muted);font-size:12px;line-height:1.35;margin-top:5px}
.header-text{min-width:0;flex:1}
.chevron{color:var(--muted);flex:none;display:flex;align-items:center}
.power{width:100px;min-width:100px;height:var(--control);flex:none;font-size:14px;white-space:nowrap;padding:9px 12px;border-radius:9px}
.body{border-top:1px solid var(--stroke);padding:16px 0 17px;display:grid;grid-template-columns:minmax(0,1fr) minmax(0,1fr);column-gap:24px;row-gap:13px}
.body-part{display:grid;gap:10px;min-width:0;align-content:start}
.body-part+.body-part{border-left:1px solid var(--stroke);padding-left:24px}
.level-label{font-size:13px;font-weight:550}
.range-row{display:flex;gap:8px;align-items:center}
.step{width:var(--control);height:var(--control);padding:0;flex:none}
.step svg{width:18px;height:18px;display:block}
input[type=range]{appearance:none;-webkit-appearance:none;width:100%;min-width:0;background:transparent;margin:0;height:32px;accent-color:var(--amber)}
input[type=range]:disabled,input[type=range][aria-disabled=true]{opacity:.55}
input[type=range]::-webkit-slider-runnable-track{height:6px;border-radius:6px;background:linear-gradient(to right,var(--amber) 0 var(--p,0%),var(--track) var(--p,0%) 100%)}
input[type=range]::-webkit-slider-thumb{appearance:none;-webkit-appearance:none;width:19px;height:19px;border-radius:50%;background:var(--amber);border:2px solid var(--surface);margin-top:-6.5px}
input[type=range]::-moz-range-track{height:6px;border-radius:6px;background:var(--track)}
input[type=range]::-moz-range-progress{background:var(--amber);height:6px}
input[type=range]::-moz-range-thumb{background:var(--amber);width:17px;height:17px;border-radius:50%;border:1px solid var(--surface)}
.range-unknown{flex:1;height:6px;border-radius:6px;background:var(--track)}
.resync-row{grid-column:1/-1;border-top:1px solid var(--stroke);padding-top:10px;display:flex;justify-content:space-between;align-items:center;gap:12px}
.resync-copy{min-width:0}
.resync-copy h3{font-size:15px;font-weight:600;line-height:1.2}
.resync-copy p{margin-top:3px;font-size:12px;line-height:1.4;color:var(--muted)}
.command-slot .command-label{display:inline-flex;align-items:center;justify-content:center;gap:7px}
.setting{border:1px solid var(--stroke);background:var(--surface);border-radius:12px;display:flex;align-items:center;justify-content:space-between;gap:9px;padding:14px}
.setting .info{display:flex;align-items:center;gap:11px;min-width:0}
.switch{width:46px;height:26px;flex:none;border-radius:30px;background:var(--switch-off);display:flex;align-items:center;padding:3px}
.switch::after{content:"";width:20px;height:20px;border-radius:50%;background:var(--fg)}
.switch.enabled{background:var(--amber);justify-content:flex-end}
.switch.enabled::after{background:var(--ambertext)}
.switch.unknown::after{visibility:hidden}
.availability{border:0;background:transparent;padding:0 3px;min-width:52px}
.availability:disabled{opacity:1}
.hint,.footer{font-size:12px;color:var(--muted)}
#preference-hint{margin-top:4px}
.note{font-size:13px;color:var(--muted)}
.footer{margin-top:auto;display:flex;justify-content:space-between;align-items:center;gap:10px;flex-wrap:wrap;border-top:1px solid var(--stroke);padding-top:12px}
.initial{flex:1;display:grid;place-content:center;justify-items:center;gap:10px;text-align:center}
.initial .spinner{display:block;color:var(--amber);width:28px;height:28px}
.command-slot{display:inline-grid;place-items:center;min-width:0}
.command-slot>*{grid-area:1/1}
:is([aria-busy=true] .command-slot,.command-slot[aria-busy=true]) .command-label{visibility:hidden}
:is([aria-busy=true] .command-slot,.command-slot[aria-busy=true]) .spinner{display:block}
.command-slot .spinner{color:var(--amber)}
.selected .command-slot .spinner{background:var(--ambertext);box-shadow:0 0 0 2px var(--ambertext)}
.scene-icon .spinner,.lamp-glyph .spinner{width:100%;height:100%}
.lamp-glyph.command-slot{padding:10px}
.feedback-area{position:fixed;inset:auto 14px 14px;z-index:2;max-width:520px;margin:auto;pointer-events:none}
.feedback-area>div{display:flex;align-items:center;justify-content:space-between;gap:10px;padding:8px 12px;margin-top:8px;background:var(--surface);border:1px solid var(--amber);border-radius:9px;color:var(--amber);pointer-events:auto}
#connection,#error{color:var(--amber)}
#error:empty{display:none}
.visually-hidden{position:absolute;width:1px;height:1px;overflow:hidden;clip-path:inset(50%);white-space:nowrap}
.spinner{display:none;width:1em;height:1em;border:2px solid currentColor;border-inline-end-color:transparent;border-radius:50%}
.spinner{animation:spin .75s linear infinite}
#logout[aria-busy=true] .spinner{display:block}
#logout[aria-busy=true] svg{display:none}
@keyframes spin{to{transform:rotate(1turn)}}
@media(prefers-reduced-motion:reduce){.spinner{animation:none}}
@container(max-width:600px){
  .top{padding:16px 15px}
  .content{padding:18px 14px;gap:20px}
  .view{gap:21px}
  .master{grid-template-columns:1fr;padding:14px;gap:13px}
  .master .part+.part{padding:13px 0 0;border-left:0;border-top:1px solid var(--stroke)}
  .master-brightness{padding-top:13px}
  .scenes{grid-template-columns:repeat(3,minmax(0,1fr))}
  .section-heading h2{font-size:20px}
  .page-heading h2{font-size:24px}
  .light{padding:0 12px}
  .light-head,.expand-head,.static-head{gap:8px}
  .device-name{font-size:15px}
  .power,.action{width:auto;min-width:72px;padding:8px 10px}
  #scene-toggle{width:100px;min-width:100px;height:var(--control);min-height:var(--control);padding:9px 12px}
  .body{grid-template-columns:1fr;gap:15px;padding:14px 0}
  .body-part+.body-part{padding:0;border:0}
  .footer{flex-direction:column;text-align:center}
}
</style>
<script src="/auth.js" defer></script><script src="/dashboard.js" defer></script>
</head><body><div class="app">
<header class="top">
  <div><h1 class="brand">Wavora</h1><p class="tagline">Atmosphere, engineered.</p></div>
  <nav class="nav-actions" aria-label="Dashboard navigation">
    <button type="button" class="icon-button" id="view-toggle" aria-label="Settings" disabled></button>
    <button type="button" class="icon-button" id="logout" title="Sign out"><span class="spinner" aria-hidden="true"></span><svg aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><path d="M11 4H4v16h7M10 12h11m-4-4 4 4-4 4"/></svg><span class="button-label visually-hidden">Sign out</span></button>
  </nav>
</header>
<main class="content">
  <div class="initial" id="initial"><span class="spinner" id="initial-spinner" aria-hidden="true"></span><p id="initial-status" role="status">Loading dashboard…</p><button id="retry" type="button" hidden>Retry</button></div>
  <p id="command-status" class="visually-hidden" role="status"></p>
  <section class="view" id="dashboard" hidden>
    <div class="section-heading page-heading"><div><h2 id="dashboard-heading" tabindex="-1">Lighting</h2><p id="light-count">Loading lights…</p></div><span id="global-resync"></span></div>
    <div class="master">
      <div class="part"><h3>Power</h3><div class="segmented" id="master" aria-label="Master power"></div></div>
      <div class="part"><h3>Temperature preference</h3><div class="segmented" id="preference"></div></div>
      <div class="master-brightness"><h3>Brightness <span class="mixed-label" id="master-brightness-state" hidden>Average</span></h3><div class="range-row" id="master-brightness"></div></div>
      <p class="master-hint" id="preference-hint" hidden><svg aria-hidden="true" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="9"/><path d="M12 11v5m0-8h.01"/></svg><span>Resync required</span></p>
    </div>
    <section class="section">
      <div class="section-heading"><div><h2 id="scenes-heading" tabindex="-1">Scenes</h2><p>Set the atmosphere.</p></div><button id="scene-toggle" class="action" type="button" aria-controls="scene-details" aria-expanded="false" hidden><span class="details-label">Details</span></button></div><p id="scene-selected-label" class="visually-hidden">Last successfully applied scene, based on estimates</p><div class="scenes" id="scenes"></div>
    </section>
    <section class="section">
      <div class="section-heading"><div><h2 id="lights-heading" tabindex="-1">Lights</h2><p>Adjust each light independently.</p></div></div><div class="lights" id="lights"></div>
    </section>
  </section>
  <section class="view" id="settings" hidden>
    <div class="section-heading page-heading"><div><h2 id="settings-heading" tabindex="-1">Settings</h2><p>Light availability</p></div></div>
    <section class="section">
      <div class="settings-list" id="availability"></div>
      <p class="note">Disabling a light leaves its physical power unchanged. It is excluded from master commands, scenes and individual controls.</p>
    </section>
  </section>
  <p id="status" class="visually-hidden" role="status"></p><p id="error" role="alert"></p>
  <aside class="feedback-area"><div id="scene-notice" hidden><p id="scene-message" role="status"></p></div><div id="warning" hidden><p id="warning-message" role="alert"></p><button id="dismiss" type="button">Dismiss</button></div></aside>
  <noscript><p>JavaScript is required to load lighting state and sign out.</p></noscript>
  <footer class="footer"><div><p id="connection" role="status">Connecting to hub…</p><p id="queue"></p></div><span>Light states are estimates · Trusted LAN only · HTTP is not encrypted</span></footer>
</main></div>
<section id="scene-details" class="overlay-panel" aria-labelledby="scene-title" hidden>
  <div class="panel-heading"><h2 id="scene-title"></h2><button type="button" class="icon-button" id="scene-close" aria-label="Close Details"></button></div>
  <ul id="scene-targets" class="scene-targets" role="list"></ul>
</section>
<dialog id="resync-dialog" class="overlay-panel" aria-labelledby="resync-title" aria-describedby="resync-description">
  <div class="panel-heading"><h2 id="resync-title" tabindex="-1"></h2><button type="button" class="icon-button" id="resync-close" aria-label="Close Resync"></button></div>
  <form id="resync-form">
    <p id="resync-description">Reset brightness to minimum and, optionally, temperature to warmest.<span id="resync-summary" aria-live="polite"></span></p>
    <fieldset><legend class="visually-hidden">Levels to reset</legend>
      <label><input type="radio" name="kind" value="brightness"> Brightness only</label>
      <label><input type="radio" name="kind" value="full" checked> Brightness and temperature</label>
    </fieldset>
    <div class="modal-actions"><button type="button" id="resync-cancel">Cancel</button><button type="submit" class="selected" id="resync-confirm">Resync</button></div>
  </form>
</dialog>
</body></html>)HTML";

}  // namespace web
}  // namespace wavora
