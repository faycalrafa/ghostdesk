/* GhostDesk — start-up wiring for host status polling and the connection card controls */
import { onLanguageChange } from './i18n.js';
import { fetchStatus, onStatusChange, renderConnectionControls } from './session-controls.js';

function initGhostDeskUI() {
  const paint = () => renderConnectionControls();
  onStatusChange(paint);
  onLanguageChange(paint);
  // The card is not repainted while hidden, so paint when it is shown or uncovered.
  const connection = document.getElementById('connection');
  if (connection) new MutationObserver(paint).observe(connection, { attributeFilter: ['hidden'] });
  document.getElementById('panel')?.addEventListener('close', paint);
  document.getElementById('dataSaverButton')?.addEventListener('click', () => queueMicrotask(paint));
  paint();
  fetchStatus();
  setInterval(() => {
    if (!document.hidden) fetchStatus();
  }, 5000);
}

if (document.readyState === 'loading') {
  document.addEventListener('DOMContentLoaded', initGhostDeskUI, { once: true });
} else {
  initGhostDeskUI();
}
