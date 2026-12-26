// Defines the outer panel element in the head, after the ingameUi template
// imports and before the body is parsed, following the MSFS toolbar panel
// examples. main.tsx keeps a guarded fallback for contexts without
// TemplateElement (such as a plain browser).
(function () {
  // If panel.js fails before Preact mounts, show the error instead of a blank frame.
  window.addEventListener('error', function (e) {
    try {
      console.error('[LA-MSFS] panel error:', e && e.message, e && e.filename, e && e.lineno);
      var app = document.getElementById('app');
      if (app && app.childElementCount === 0) {
        app.textContent = 'LA-MSFS panel error: ' + ((e && e.message) || 'unknown error');
      }
    } catch (_) {}
  });
  if (typeof TemplateElement === 'undefined' || !window.customElements) return;
  if (window.customElements.get('la-msfs-panel')) return;
  class LAMsfsPanel extends TemplateElement {
    connectedCallback() {
      if (typeof super.connectedCallback === 'function') super.connectedCallback();
      window.__laPanelUi = this.querySelector('ingame-ui');
    }
  }
  try {
    window.customElements.define('la-msfs-panel', LAMsfsPanel);
  } catch (err) {
    console.error('[LA-MSFS] panel element registration failed', err);
  }
})();
