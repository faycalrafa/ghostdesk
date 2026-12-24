"""Browser check: a physical controller reported by the Android app takes over and lets go."""
from __future__ import annotations

from typing import Any

DISPLAY = {"id": "pad-1", "name": "Main", "width": 1920, "height": 1080, "pixelWidth": 1920, "pixelHeight": 1080,
           "isMain": True, "isVirtual": False, "canRestore": False}
STATUS = {"name": "smoke-host", "platform": "linux", "codecs": ["H264"], "displays": [DISPLAY], "language": "en",
          "update": None, "gamepad": {"available": True, "reason": ""}}

# The mock host never connects, so the connection card is kept out of the way.
FLOW = """(() => {
  const $ = (id) => document.getElementById(id);
  const card = $('connection');
  card.hidden = true;
  new MutationObserver(() => { if (!card.hidden) card.hidden = true; }).observe(card, { attributeFilter: ['hidden'] });
  const send = window.__ghostdeskController;
  const press = () => { send({ connected: true }); send({ connected: true, buttons: 1 }); };
  const click = (selector) => { $('gamepadButton').click(); $('gamepadMenu').querySelector(selector).click(); };
  const mode = () => (!$('gamepadLayer').hidden && $('gamepadLayer').children.length ? 'screen'
    : $('gamepadButton').getAttribute('aria-pressed') === 'true' ? 'physical' : 'off');
  const seen = {};
  send({ connected: true, lx: 1 });
  seen.stickOnly = mode();
  press();
  seen.press = mode();
  send({ connected: false });
  seen.lost = mode();
  seen.told = $('gamepadNotice').textContent.length > 0;
  press();
  seen.back = mode();
  click('[data-action=off]');
  press();
  seen.offStays = mode();
  click('[data-preset=playstation]');
  seen.chosen = mode();
  click('[data-action=edit]');
  const parts = [...$('gamepadLayer').children]; // the editor made these editable; new ones would not be
  send({ connected: false });
  seen.editorKeepsParts = parts.length > 0 && parts.every((part) => part.isConnected) && document.body.classList.contains('gp-editing');
  window.__ghostdeskBack();
  seen.afterEditor = mode();
  seen.playMode = document.body.classList.contains('gamepad-on');
  return seen;
})()"""

EXPECTED = {"stickOnly": "off", "press": "physical", "lost": "screen", "told": True, "back": "physical",
            "offStays": "off", "chosen": "physical", "editorKeepsParts": True, "afterEditor": "screen",
            "playMode": True}


def run_physical_controller_check(cdp: Any, base_url: str, status_state: dict[str, Any], wait_until: Any) -> None:
    previous = dict(status_state)
    status_state.clear()
    status_state.update(STATUS)
    target_id = cdp.call("Target.createTarget", {"url": "about:blank"})["targetId"]
    sid = cdp.call("Target.attachToTarget", {"targetId": target_id, "flatten": True})["sessionId"]
    try:
        cdp.call("Page.enable", session_id=sid)
        cdp.call("Runtime.enable", session_id=sid)
        cdp.call("Emulation.setDeviceMetricsOverride", {"width": 844, "height": 390, "deviceScaleFactor": 2, "mobile": True}, session_id=sid)
        cdp.call("Page.addScriptToEvaluateOnNewDocument", {"source": "window.GhostDeskAndroid={gamepadSupported:()=>true};"}, session_id=sid)
        cdp.call("Page.navigate", {"url": base_url + "/"}, session_id=sid)
        wait_until(lambda: cdp.evaluate("!!window.__ghostdeskController && !document.getElementById('gamepadButton').hidden", sid), "controller button")
        seen = cdp.evaluate(FLOW, sid)
        if seen != EXPECTED:
            raise RuntimeError(f"Unexpected physical controller result: {seen!r}")
    finally:
        cdp.call("Target.closeTarget", {"targetId": target_id})
        status_state.clear()
        status_state.update(previous)
