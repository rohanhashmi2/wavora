#pragma once

namespace wavora {
namespace web {

#define WAVORA_PAGE_START \
  "<!doctype html><html lang=\"en\"><meta charset=\"utf-8\">" \
  "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">" \
  "<title>Wavora</title><style>" \
  ":root{color-scheme:dark;--background:#171715;--surface:#252522;--input-surface:#1E1E1C;" \
  "--border:#3A3A35;--text:#F2EDE5;--muted:#BDB8AD;--accent:#E9B779;--on-accent:#21180E;" \
  "--focus:#F4CF99;--danger:#F0A3A3;--radius-card:16px;--radius-control:8px}" \
  "*{box-sizing:border-box}body{margin:0;min-block-size:100vh;min-block-size:100dvh;padding:16px;" \
  "display:grid;place-items:center;font:1rem/1.4 system-ui;background:var(--background);color:var(--text)}" \
  "main{inline-size:100%;max-inline-size:28rem;min-inline-size:0;padding:clamp(24px,6vw,32px);" \
  "background:var(--surface);border:1px solid var(--border);border-radius:var(--radius-card);text-align:center}" \
  "h1{margin:0;font-size:2rem;line-height:1.15}.subtitle{margin:8px 0 0;color:var(--text);font-weight:600}" \
  "p{margin:12px 0 0;color:var(--muted)}" \
  ".notice{margin-block-start:12px;color:var(--muted);font-size:.8125rem;text-align:center}" \
  "form{text-align:start;margin:24px 0 0}.field+.field{margin-block-start:12px}" \
  "label{display:block;margin-block-end:4px;font-size:.875rem;font-weight:600}" \
  "input,button{inline-size:100%;min-block-size:44px;font:inherit;border-radius:var(--radius-control)}" \
  "input{display:block;padding:8px 12px;border:1px solid var(--border);" \
  "background:var(--input-surface);color:var(--text);caret-color:var(--text)}" \
  "input:autofill{box-shadow:0 0 0 1000px var(--input-surface) inset;color:var(--text)}" \
  "input:-webkit-autofill{-webkit-box-shadow:0 0 0 1000px var(--input-surface) inset;" \
  "-webkit-text-fill-color:var(--text);caret-color:var(--text)}" \
  "button{display:flex;align-items:center;justify-content:center;gap:8px;margin-block-start:16px;padding:8px 12px;" \
  "background:var(--accent);color:var(--on-accent);border:1px solid transparent;font-weight:700;cursor:pointer}" \
  "button:disabled{cursor:progress}.spinner{display:none;inline-size:1em;block-size:1em;flex:none;" \
  "border:2px solid currentColor;border-inline-end-color:transparent;border-radius:50%}" \
  "button[aria-busy=true]:disabled .spinner{display:block;animation:spin .75s linear infinite}" \
  "@keyframes spin{to{transform:rotate(1turn)}}@media(prefers-reduced-motion:reduce){" \
  "button[aria-busy=true]:disabled .spinner{animation:none}}" \
  ":focus-visible{outline:2px solid var(--focus);outline-offset:2px}" \
  ".feedback{margin:8px 0 0;min-block-size:1.4em;overflow-wrap:anywhere;" \
  "color:var(--danger);font-size:.875rem;text-align:center}" \
  ".visually-hidden{position:absolute;inline-size:1px;block-size:1px;overflow:hidden;" \
  "clip-path:inset(50%);white-space:nowrap}</style><main><h1>Wavora</h1>"

#define WAVORA_FEEDBACK \
  "<p id=\"status\" class=\"visually-hidden\" role=\"status\"></p>" \
  "<p id=\"error\" class=\"feedback\" role=\"alert\"></p>"

#define WAVORA_NOTICE \
  "<footer class=\"notice\">Trusted LAN only. This HTTP connection is not encrypted.</footer>"

constexpr char kLockedPage[] = WAVORA_PAGE_START
  "<p class=\"subtitle\">Setup is locked</p><p>Authentication is not yet configured or is unavailable. "
  "Use the local USB provisioning client to check administrator status.</p>" WAVORA_NOTICE "</main></html>";

constexpr char kLoginPage[] = WAVORA_PAGE_START
  "<p class=\"subtitle\">Sign in to your lighting hub</p>"
  "<form id=\"login\" method=\"post\" action=\"/api/v1/session\">"
  "<div class=\"field\"><label for=\"username\">Username</label><input id=\"username\" name=\"username\" "
  "autocomplete=\"username\" value=\"admin\" required maxlength=\"32\" autocapitalize=\"none\" spellcheck=\"false\"></div>"
  "<div class=\"field\"><label for=\"password\">Password</label><input id=\"password\" name=\"password\" type=\"password\" "
  "autocomplete=\"current-password\" required maxlength=\"64\" spellcheck=\"false\"></div>"
  "<button type=\"submit\"><span class=\"spinner\" aria-hidden=\"true\"></span><span class=\"button-label\">Sign in</span></button>"
  "</form>" WAVORA_FEEDBACK "<noscript><p>JavaScript is required to sign in.</p></noscript>"
  WAVORA_NOTICE "<script src=\"/auth.js\" defer></script></main></html>";

constexpr char kSignedInPage[] = WAVORA_PAGE_START
  "<p class=\"subtitle\">Signed in to Wavora</p><p>Network lighting control is not available.</p>"
  "<button type=\"button\" id=\"logout\"><span class=\"spinner\" aria-hidden=\"true\"></span>"
  "<span class=\"button-label\">Sign out</span></button>" WAVORA_FEEDBACK
  "<noscript><p>JavaScript is required to sign out.</p></noscript>"
  WAVORA_NOTICE "<script src=\"/auth.js\" defer></script></main></html>";

#undef WAVORA_PAGE_START
#undef WAVORA_FEEDBACK
#undef WAVORA_NOTICE

constexpr char kScript[] = R"JS(
'use strict';
const session = '/api/v1/session';
const status = document.getElementById('status');
const error = document.getElementById('error');
const login = document.getElementById('login');
const logout = document.getElementById('logout');
function options(method, headers, body) {
  return {method, headers, body, credentials: 'same-origin', cache: 'no-store', redirect: 'error'};
}
function setBusy(button, busy, label) {
  button.disabled = busy;
  button.setAttribute('aria-busy', String(busy));
  button.querySelector('.button-label').textContent = label;
  status.textContent = busy ? label : '';
  if (busy) error.textContent = '';
}
if (login) login.addEventListener('submit', async (event) => {
  event.preventDefault();
  const button = login.querySelector('button');
  if (button.disabled) return;
  setBusy(button, true, 'Signing in…');
  let navigating = false;
  try {
    const body = JSON.stringify({username: login.elements.username.value, password: login.elements.password.value});
    const response = await fetch(session, options('POST', {'Content-Type': 'application/json'}, body));
    if (response.ok) { location.replace('/'); navigating = true; return; }
    error.textContent = ({
      401: 'Username or password did not match.',
      409: 'All session slots are in use. Sign out from another client or wait for expiry.',
      429: 'Too many attempts. Wait a minute before trying again.'
    })[response.status] || 'Sign-in unavailable. Try again or check setup over USB.';
  } catch {
    error.textContent = 'Connection interrupted. Reload to check whether you are signed in.';
  } finally { if (!navigating) setBusy(button, false, 'Sign in'); }
});
if (logout) logout.addEventListener('click', async () => {
  if (logout.disabled) return;
  setBusy(logout, true, 'Signing out…');
  let navigating = false;
  try {
    const current = await fetch(session, options('GET'));
    if (current.status === 401) { location.replace('/'); navigating = true; return; }
    if (!current.ok) throw new Error();
    const {csrfToken} = await current.json();
    const response = await fetch(session, options('DELETE', {'X-CSRF-Token': csrfToken}));
    if (response.ok || response.status === 401) { location.replace('/'); navigating = true; return; }
    throw new Error();
  } catch {
    error.textContent = 'Could not confirm sign-out. Try again or check your connection.';
  } finally { if (!navigating) setBusy(logout, false, 'Sign out'); }
});
)JS";

}  // namespace web
}  // namespace wavora
