/* GhostDesk — start-up wiring for host status polling and the connection card controls */
import { onLanguageChange } from './i18n.js';
import { fetchStatus, onStatusChange, renderConnectionControls } from './session-controls.js';

function initGhostDeskUI() {
  const paint = () => renderConnectionControls();
  onStatusChange(paint);
  onLanguageChange(paint);
  paint();
  fetchStatus();
  setInterval(() => {
    if (!document.hidden) fetchStatus().then(paint);
  }, 5000);
}

if (document.readyState === 'loading') {
  document.addEventListener('DOMContentLoaded', initGhostDeskUI, { once: true });
} else {
  initGhostDeskUI();
}
