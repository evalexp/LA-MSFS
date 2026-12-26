import { render } from 'preact';

import { App } from './App';
import './panel.css';

// MSFS loads InGamePanels HTML through a TemplateElement custom element. The
// outer wrapper mirrors the official toolbar-panel examples; in the browser
// preview TemplateElement is absent and the element falls back to HTMLElement.
function definePanelElement(): void {
  const w = window as unknown as {
    customElements?: CustomElementRegistry;
    TemplateElement?: new () => HTMLElement;
    HTMLElement: typeof HTMLElement;
    __laPanelUi?: Element | null;
  };
  if (!w.customElements || w.customElements.get('la-msfs-panel')) return;
  const Base = typeof w.TemplateElement === 'function' ? w.TemplateElement : w.HTMLElement;
  class LAMsfsPanel extends Base {
    connectedCallback(): void {
      const proto = Base.prototype as unknown as { connectedCallback?: () => void };
      if (typeof proto.connectedCallback === 'function') proto.connectedCallback.call(this);
      w.__laPanelUi = this.querySelector('ingame-ui');
    }
  }
  try {
    w.customElements.define('la-msfs-panel', LAMsfsPanel);
  } catch (err) {
    console.error('[LA-MSFS] panel element registration failed', err);
  }
}

function mount(): void {
  definePanelElement();
  const root = document.getElementById('app');
  if (!root) {
    console.error('[LA-MSFS] #app not found');
    return;
  }
  try {
    render(<App />, root);
  } catch (err) {
    console.error('[LA-MSFS] panel mount failed', err);
    root.textContent = `LA-MSFS panel failed to start: ${err instanceof Error ? err.message : String(err)}`;
  }
}

if (document.readyState === 'loading') {
  document.addEventListener('DOMContentLoaded', mount, { once: true });
} else {
  mount();
}
