export const I18N_VERSION = 'f5d2f4cfff20';
/* cap-exception: core module exceeding 500 lines (English dictionary) */

export const SUPPORTED_LOCALES = [
  'en',
  'zh-Hans',
  'zh-Hant',
  'ja',
  'ko',
  'de',
  'fr',
  'es',
  'pt',
];

const SUPPORTED_SET = new Set(SUPPORTED_LOCALES);
const DEFAULT_BASE = '/i18n'; // served by the host with the viewer
const DEFAULT_FETCH_TIMEOUT_MS = 4000;
const STORAGE_PREFIX = 'ghostdesk.i18n.';

const EN_DICT = {
  "stage.aria": "Remote desktop",
  "hud.connecting": "Connecting…",
  "hud.waiting": "Waiting…",
  "hud.loss": "{pct}% loss",
  "hud.video": "video {ms} ms",
  "hud.audio": "sound {ms} ms",
  "net.slowHint": "Slow connection",
  "net.slowHintCheckRelay": "Slow connection · Check relay in Stream",
  "net.deviceBehind": "This device cannot keep up with the picture",
  "net.lowerQuality": "Lower quality",
  "net.switchedH264": "Switched to H.264 for smoother playback.",
  "toast.dismiss": "Dismiss",
  "drop.downloads.title": "Downloads",
  "drop.desktop.title": "Desktop",
  "drop.clipboard.title": "Clipboard",
  "drop.default": "Default",
  "drop.copyToDesktop": "Copy to Desktop",
  "drop.copyToFolder": "Copy to {name}",
  "drop.copyToDownloads": "Copy to Downloads",
  "drop.pasteInto": "Drop to paste into {name}",
  "mouse.controls": "Mouse controls",
  "mouse.left.aria": "Left click or hold to drag",
  "mouse.mid.aria": "Middle click or hold to drag",
  "mouse.right.aria": "Right click or hold to drag",
  "keys.special": "Special keys",
  "keys.hide": "Hide keyboard",
  "keys.fn": "Fn",
  "keys.fkeys": "F*",
  "conn.connecting": "Connecting to your desktop…",
  "conn.connectingTo": "Connecting to {name}…",
  "conn.authPrompt": "Enter access token to connect",
  "conn.authPlaceholder": "Access token",
  "conn.connect": "Connect",
  "conn.badToken": "Incorrect passcode.",
  "conn.switchDirection": "Disconnect and switch",
  "conn.cancel": "Cancel",
  "conn.reconnect": "Reconnect",
  "conn.failed": "Couldn’t connect to the remote desktop.",
  "ai.copied": "Copied",
  "issue.info": "Issue Info",
  "conn.enableDataSaver": "Enable Data Saver",
  "conn.tryH264": "Switch to H.264",
  "conn.diagIce": "Connecting to host…",
  "conn.diagNoVideo": "Connected · waiting for video…",
  "conn.diagDecode": "Connected · starting video…",
  "conn.addVirtual": "Add virtual display",
  "conn.sameDevice": "This is your own desktop. Choose another desktop from the GhostDesk menu.",
  "conn.displayGone": "This display is no longer connected.",
  "conn.needScreenPerm": "Enable Screen Recording on the host to view its desktop.",
  "conn.noDisplay": "No display connected on this device.",
  "conn.activeOtherTab": "This display is active in another tab.",
  "conn.noWebRTC": "This browser does not support WebRTC.",
  "conn.directionSwitched": "Control switched to the other desktop.",
  "conn.lost": "Connection lost.",
  "conn.sessionLocked": "Windows is locked. Unlock it on the host or enable Remote Unlock.",
  "conn.reverseControl": "{name} is controlling this device. Switching will disconnect its remote desktop sessions with this device.",
  "conn.kept": "Existing connection kept.",
  "dock.more": "More controls",
  "dock.muted": "Muted",
  "dock.updateHost": "Update host",
  "toolbar.aria": "Desktop controls",
  "toolbar.pin": "Pin toolbar",
  "toolbar.pinTitle": "Pin toolbar (keep visible)",
  "toolbar.unpinTitle": "Unpin toolbar (auto-hide)",
  "toolbar.display": "Display",
  "toolbar.displayTitle": "Display & resolution",
  "toolbar.sound": "Sound",
  "toolbar.mute": "Mute remote sound",
  "toolbar.unmute": "Unmute remote sound",
  "toolbar.mouse": "Mouse",
  "toolbar.mouseAria": "Toggle mouse buttons",
  "toolbar.clipboard": "Clipboard",
  "toolbar.sendFile": "Send file",
  "toolbar.keys": "Keys",
  "toolbar.fullscreen": "Full screen",
  "toolbar.exitFullscreen": "Exit full screen",
  "toolbar.fullscreenAria": "Toggle full screen",
  "toolbar.showControls": "Show controls",
  "toolbar.remoteInput": "Remote text input",
  "panel.displays": "Displays",
  "panel.scale": "Scale",
  "panel.fit": "Fit",
  "panel.actual": "1:1",
  "panel.openNewTab": "Open in new tab",
  "panel.openNamedNewTab": "Open {name} in new tab",
  "panel.removeVirtual": "Remove virtual display",
  "panel.addVirtualRow": "+ Add virtual display",
  "panel.addingVirtualDriver": "Setting up virtual display… approve any Windows driver prompt if shown",
  "panel.addVirtualTitle": "Create a virtual display matched 1:1 to this screen",
  "panel.dataSaver": "Data Saver",
  "quality.native": "Native",
  "quality.auto": "Auto (max)",
  "quality.fps": "{n} fps",
  "quality.saver": "Data Saver",
  "panel.statsHud": "Stats HUD",
  "panel.on": "On",
  "panel.sendCad": "Send Ctrl+Alt+Del",
  "sas.requiresUnlock": "Enable Remote Unlock in the Windows GhostDesk app to send Ctrl+Alt+Del.",
  "panel.advanced": "Advanced & diagnostics",
  "panel.codec": "Codec",
  "panel.hdr": "HDR",
  "panel.swapCtrlCmd": "Swap Ctrl / Cmd",
  "panel.automatic": "Automatic",
  "panel.automaticCodec": "Automatic ({codec})",
  "panel.relayFixAction": "Copy diagnostics",
  "panel.relayFixCopied": "Copied",
  "read.encoder": "Host encoder",
  "read.decoder": "Browser decoder",
  "read.connection": "Connection",
  "read.direct": "Direct",
  "read.lan": "Local network",
  "read.waitMedia": "Waiting for media…",
  "read.waitEncoder": "Waiting for encoder…",
  "read.waitNetwork": "Waiting for network…",
  "read.dropped": "dropped {n}",
  "wol.section": "Offline devices on this LAN",
  "wol.offline": "Offline",
  "wol.wake": "Wake",
  "time.justNow": "just now",
  "time.minAgo": "{n}m ago",
  "time.hourAgo": "{n}h ago",
  "time.dayAgo": "{n}d ago",
  "wol.sentVia": "Wake packet sent via {host}",
  "wol.failed": "Could not wake device",
  "panel.relayFixPrompt": "Read https://github.com/faycalrafa/ghostdesk and diagnose why GhostDesk on {host} is relayed via {path}{detail}, then help me switch to a direct P2P connection.",
  "mode.retina": "Retina",
  "mode.retinaAria": "Retina scaling",
  "mode.retinaNote": "macOS uses 1× or 2× scaling.",
  "mode.match": "Match my screen",
  "mode.matchSize": "Match my screen ({size})",
  "mode.matchedSize": "Matched ({size})",
  "mode.matchVirtualTitle": "Apply this resolution to the virtual display",
  "mode.matchPhysicalTitle": "Change the resolution on the host Mac’s monitor",
  "mode.restore": "Restore",
  "mode.useVirtual": "Use a virtual display",
  "mode.hostResolution": "Host resolution",
  "transfer.uploadFailed": "Upload failed.",
  "transfer.networkError": "Network error during upload.",
  "transfer.copiedOn": "Copied on {name}",
  "transfer.copy": "Copy",
  "transfer.pasteTo": "Paste to {name}",
  "transfer.paste": "Paste",
  "transfer.pasteImage": "Send image",
  "transfer.syncedToHost": "Clipboard synced to host",
  "transfer.clipboardEmpty": "Clipboard is empty.",
  "transfer.downloadLabel": "Download \"{name}\" ({size})",
  "transfer.download": "Download",
  "transfer.fileCount": "{count} files",
  "transfer.queueAria": "File transfers",
  "transfer.queueTitle": "Transfers ({active} active)",
  "transfer.queueDone": "Transfers",
  "transfer.collapse": "Collapse",
  "transfer.expand": "Expand",
  "transfer.cancel": "Cancel",
  "transfer.cancelled": "Cancelled",
  "transfer.emptyFolder": "No files found in dropped folder.",
  "transfer.savedToDownloads": "Saved to Downloads",
  "transfer.savedToDesktop": "Saved to Desktop",
  "transfer.copiedToClipboard": "Copied to remote clipboard",
  "transfer.toastSavedDownloads": "Saved to Downloads · {summary}",
  "transfer.toastSavedDesktop": "Saved to Desktop · {summary}",
  "transfer.toastCopiedClipboard": "Copied to remote clipboard · {summary}",
  "transfer.savedToFolder": "Saved to {name}",
  "transfer.toastSavedFolder": "Saved to {name} · {summary}",
  "transfer.toastPastedInto": "Pasted into {name} · {summary}",
  "transfer.toastPasteManual": "Copied to remote clipboard — press {shortcut}",
  "transfer.etaSeconds": "{s}s left",
  "transfer.etaMinutes": "{m}m {s}s left",
  "transfer.folderProgress": "{name}/ ({done}/{total} files)",
  "transfer.multiProgress": "{count} items ({done}/{total} files)",
  "update.buttonAria": "Update host",
  "update.buttonTitle": "Update host to v{version}",
  "update.panelTitle": "New Version",
  "update.action": "Update Host",
  "update.downloading": "Downloading v{version}… {pct}%",
  "update.verifying": "Verifying update…",
  "update.installing": "Installing & restarting…",
  "update.reconnectingTitle": "Updating host to v{version}…",
  "update.reconnectingSub": "Reconnecting automatically once the host restarts.",
  "update.completedToast": "Host updated to v{version}",
  "update.failed": "Host update failed.",
  "cc.title": "Control Center",
  "cc.close": "Close",
  "cc.session": "Session",
  "cc.stream": "Stream",
  "cc.input": "Input",
  "cc.host": "Host",
  "cc.mode": "Session mode",
  "cc.modeOpen": "Open",
  "cc.modeOpenDesc": "Control the active desktop",
  "cc.modeOff": "Screen off",
  "cc.modeOffDesc": "Use a virtual display with the monitor off",
  "cc.modeNew": "New session",
  "cc.modeNewDesc": "Start a separate desktop",
  "cc.screen": "Physical screen",
  "cc.screenDesc": "Turn the host monitor off for privacy",
  "cc.endIsolated": "End separate session",
  "cc.failed": "The host could not make this change",
  "cc.locked": "Session locked",
  "cc.lockedDesc": "Enter your Linux password to unlock this desktop",
  "cc.password": "Linux account password",
  "cc.unlock": "Unlock",
  "cc.unlockFailed": "Could not unlock",
  "cc.quality": "Quality",
  "cc.resolution": "Resolution",
  "cc.refresh": "Refresh rate",
  "cc.nativeDesc": "Full desktop resolution",
  "cc.encoder": "Encoder",
  "cc.gpu": "GPU",
  "cc.codecs": "Codecs",
  "cc.pointer": "Pointer",
  "cc.pointerButtons": "Trackpad and buttons",
  "cc.pointerTrackpad": "Trackpad",
  "cc.pointerDirect": "Direct touch",
  "cc.code": "Session code",
  "cc.show": "Show",
  "cc.hide": "Hide",
  "cc.copy": "Copy",
  "cc.copied": "Copied",
  "cc.updates": "Updates",
  "cc.autoUpdate": "Update automatically",
  "cc.check": "Check for updates",
  "cc.checking": "Checking…",
  "cc.upToDate": "Up to date",
  "cc.available": "Version {version} is available",
  "cc.install": "Install update",
  "cc.restart": "Restart to apply",
  "cc.version": "Version",
  "cc.licence": "Licence",
  'gp.button': 'Controller',
  'gp.xbox': 'Xbox',
  'gp.playstation': 'PlayStation',
  'gp.generic': 'Generic',
  'gp.edit': 'Edit layout',
  'gp.off': 'Turn off',
  'gp.permission': 'The host needs permission to create controllers. Run this command on it once.',
  'gp.copyCommand': 'Copy command',
  'gp.leftStick': 'Left stick',
  'gp.rightStick': 'Right stick',
  'gp.dpad': 'D-pad',
  'gp.face': 'Face buttons',
  'gp.centre': 'Centre buttons',
  'gp.leftShoulder': 'Left shoulder',
  'gp.rightShoulder': 'Right shoulder',
  'gp.smaller': 'Smaller',
  'gp.larger': 'Larger',
  'gp.show': 'Show',
  'gp.hide': 'Hide',
  'gp.reset': 'Reset',
  'gp.cancel': 'Cancel',
  'gp.save': 'Save',
  'gp.mapping': 'Generic controller keys',
  'gp.mappingReset': 'Restore default keys',
  'gp.none': 'None',
  'gp.mouseLeft': 'Left click',
  'gp.mouseMiddle': 'Middle click',
  'gp.mouseRight': 'Right click',
  'gp.up': 'Up',
  'gp.down': 'Down',
  'gp.left': 'Left',
  'gp.right': 'Right',
  'gp.bottomButton': 'Bottom button',
  'gp.rightButton': 'Right button',
  'gp.leftButton': 'Left button',
  'gp.topButton': 'Top button',
  'gp.select': 'Left centre button',
  'gp.start': 'Right centre button',
  'gp.bumper': 'Bumper',
  'gp.trigger': 'Trigger',
  'gp.press': 'Press',
  'gp.connectFirst': 'Connect to a desktop to edit the layout.',
  'gp.copyFailed': 'Could not copy. Select the command above.',
  'gp.physicalInUse': 'Using your connected controller',
  'gp.physicalLost': 'Controller disconnected. The on-screen one is back.',
  'gp.physicalChoose': 'Controller found. Open the controller menu to choose how it works.',
  "pad.close": "Close controller",
  "pad.preset": "Controller type",
  "pad.guide": "Guide",
  "pad.controller": "Using your connected controller",
  "desk.chats": "Chats",
  "desk.newChat": "New chat",
  "desk.chooseChat": "Choose a conversation.",
  "desk.you": "You:",
  "desk.showDevice": "Show this device",
  "desk.fromDevices": "From my devices",
  "desk.sharesText": "Folders of this computer that others can open",
  "desk.noSharesText": "Choose a folder, then tick who may open it.",
  "desk.noneShared": "On {name}, share a folder with this computer.",
  "desk.stopShareAsk": "Stop sharing “{name}”?",
  "desk.stopShareText": "The folder and its files stay on this computer.",
  "desk.size": "Size",
  "desk.date": "Changed",
  "desk.dropUpload": "Drop files here to upload them.",
  "desk.dropUploadNow": "Let go to upload here",
  "desk.castKinds": "A video, a song or a picture",
  "desk.castOther": "Choose another file",
  "desk.castAlso": "Also play on",
  "desk.add": "Add",
  "desk.radio": "Radio",
  "desk.settings": "Settings",
  "desk.close": "Close",
  "desk.copied": "Copied",
  "desk.copyCode": "Copy this computer's code",
  "desk.looking": "Looking for GhostDesk…",
  "desk.downTitle": "GhostDesk is not running",
  "desk.downText": "Start it to reach your devices, and so that they can reach this computer.",
  "desk.startHost": "Start GhostDesk",
  "desk.startingHost": "Starting GhostDesk…",
  "desk.refusedTitle": "GhostDesk does not let this app in",
  "desk.refusedText": "Its key has changed. Restart GhostDesk; this window connects again by itself.",
  "desk.myDevices": "My devices",
  "desk.friends": "Friends",
  "desk.nearby": "Nearby",
  "desk.asleep": "Asleep",
  "desk.wake": "Wake",
  "desk.wakeSent": "Wake signal sent",
  "desk.noneText": "Devices need the same Wi-Fi or Tailscale network, or Bluetooth.",
  "desk.setUpTitle": "Set up your devices",
  "desk.setUpText": "With one username and passkey they pair by themselves.",
  "desk.who.everyone": "Visible to everyone",
  "desk.who.paired": "Paired devices only",
  "desk.who.nobody": "Hidden",
  "desk.removed": "Removed",
  "desk.removedText": "It pairs again only when you ask for it.",
  "desk.mismatch": "Your username, but another passkey",
  "desk.lookalike": "Uses your username, but is not one of your devices",
  "desk.viewScreen": "View screen",
  "desk.refresh": "Refresh",
  "desk.allowThere": "Allow it on {name}.",
  "desk.keyboardUse": "Use this keyboard",
  "desk.keyboardUseText": "Everything you type goes to the other device.",
  "desk.keyboardOn": "Your keyboard is connected",
  "desk.keyboardOnText": "Ctrl+Alt+Q gives it back to this computer.",
  "desk.stickyHint": "Click once for the next key, twice to hold it",
  "desk.shot.alt": "The screen of {name}",
  "desk.shot.loading": "Loading {done} of {total}",
  "desk.shot.saved": "Picture saved",
  "desk.shot.copy": "Copy picture",
  "desk.shot.fit": "Fit to the window",
  "desk.shot.permissionPhone": "Turn on GhostDesk's accessibility service on {name}.",
  "desk.shot.permissionComputer": "Start screen sharing on {name} once, then try again.",
  "desk.shot.unavailable": "{name} is locked, or its screen is off.",
  "desk.shot.slow": "This needs a faster connection than Bluetooth.",
  "desk.shot.declined": "{name} did not allow it.",
  "desk.shot.timeout": "{name} did not answer in time.",
  "desk.shot.full": "{name} is sending another picture. Try again shortly.",
  "desk.shot.unpaired": "{name} does not let this computer in.",
  "desk.shot.invalid": "Update GhostDesk on {name}.",
  "desk.shot.other": "The picture could not be fetched.",
  "desk.serviceScreen": "a picture of this screen",
  "desk.control": "Control",
  "desk.sendFiles": "Send files",
  "desk.asking": "Asking…",
  "desk.askingName": "Asking {name} for control",
  "desk.askingText": "The browser opens when it is allowed.",
  "desk.controlsThis": "Controls this computer",
  "desk.remoteHere": "Uses its remote on this computer",
  "desk.disconnect": "Disconnect",
  "desk.now": "Now",
  "desk.youWrote": "You wrote this",
  "desk.lastMessage": "Last message",
  "desk.dropHere": "Drop files here to send them to {name}",
  "desk.dropNow": "Let go to send to {name}",
  "desk.manage": "Manage",
  "desk.pairAgain": "Pair again",
  "desk.unpair": "Remove",
  "desk.unpairAsk": "Remove {name} from your devices?",
  "desk.unpairText": "A removed device has to ask again before it sends files or takes control.",
  "desk.friendTitle": "Know this device?",
  "desk.friendText": "Friends can chat, share folders and talk by walkie-talkie.",
  "desk.friendEndAsk": "Remove {name} as a friend?",
  "desk.friendEndText": "Both devices forget each other. Shared folders are closed for it.",
  "desk.askControl": "{name} wants to control this computer",
  "desk.askFile": "{name} wants to send “{file}”",
  "desk.askFiles": "{name} wants to send {count} files",
  "desk.accept": "Accept",
  "desk.moreWaiting": "{count} more",
  "desk.filesAnd": "{file} and {count} more",
  "desk.receivingPercent": "Receiving · {percent}%",
  "desk.sendingPercent": "Sending · {percent}%",
  "desk.receivingOf": "Receiving {done} of {total}",
  "desk.sendingOf": "Sending {done} of {total}",
  "desk.waitingAccept": "Waiting until it is accepted",
  "desk.savedInDownloads": "Saved in Downloads",
  "desk.sent": "Sent",
  "desk.showFile": "Show",
  "desk.why.cancelled": "Cancelled",
  "desk.why.declined": "It was refused",
  "desk.why.timeout": "Nobody answered in time",
  "desk.why.busy": "That device is busy. Try again shortly",
  "desk.why.limit": "Too many requests. Try again in ten minutes",
  "desk.why.space": "Not enough free space",
  "desk.why.hidden": "That device does not take requests from this computer",
  "desk.why.invalid": "Update GhostDesk on both devices",
  "desk.why.storage": "The files could not be read or saved",
  "desk.why.unreachable": "That device could not be reached",
  "desk.why.identity": "Another device answered in its place",
  "desk.why.connection": "The connection was lost",
  "desk.why.access": "The request failed",
  "desk.why.transfer": "The transfer failed",
  "hub.devices": "Devices",
  "hub.self": "This computer: {name} · {code}",
  "hub.none": "No devices found nearby.",
  "hub.choose": "Choose a device.",
  "hub.gone": "This device is no longer here.",
  "hub.back": "Back",
  "hub.tabs": "Features",
  "hub.own": "Your device",
  "hub.friend": "Friend",
  "hub.stranger": "Not one of your devices",
  "hub.online": "Online",
  "hub.offline": "Offline",
  "hub.phone": "Phone",
  "hub.tv": "TV",
  "hub.computer": "Computer",
  "hub.code": "Code {code}",
  "hub.addFriend": "Ask to be friends",
  "hub.endFriend": "Remove friend",
  "hub.letControl": "Let this friend control this computer without asking",
  "hub.asked": "Request sent.",
  "hub.failed": "This did not work.",
  "hub.lost": "GhostDesk is not answering. Trying again…",
  "hub.reopen": "Open this page again from the GhostDesk panel.",
  "hub.allow": "Allow",
  "hub.refuse": "Refuse",
  "hub.promptFriend": "{name} wants to be friends",
  "hub.promptService": "{name} asks to use {service}",
  "hub.service.chat": "chat",
  "hub.service.remote": "remote control",
  "hub.service.walkie": "the walkie-talkie",
  "hub.service.folder": "shared folders",
  "hub.service.av": "sound and camera",
  "hub.service.cast": "casting",
  "hub.chat.title": "Chat",
  "hub.chat.placeholder": "Message",
  "hub.chat.send": "Send",
  "hub.chat.waiting": "Waiting",
  "hub.chat.delivered": "Delivered",
  "hub.chat.hello": "Say hello to {name}.",
  "hub.chat.later": "Sent when {name} is back.",
  "hub.chat.more": "More",
  "hub.chat.clear": "Clear history",
  "hub.chat.clearConfirm": "Clear this conversation on this computer?",
  "hub.chat.block": "Block",
  "hub.chat.unblock": "Unblock",
  "hub.chat.blocked": "You blocked this device.",
  "hub.chat.count": "{count} / {max}",
  "hub.chat.unread": "{count} unread",
  "hub.route.bluetooth": "Bluetooth",
  "hub.route.direct": "Direct Wi-Fi",
  "hub.bt.switch": "Use Bluetooth when there is no network",
  "hub.bt.off": "Bluetooth is off.",
  "hub.bt.turnOn": "Turn on Bluetooth",
  "hub.bt.unavailable": "Bluetooth is not available on this computer.",
  "hub.link.opening": "Opening a direct connection to {name}…",
  "hub.link.busy": "{name} is busy. Try again later.",
  "hub.link.denied": "{name} did not allow the direct connection.",
  "hub.link.radio": "No direct connection: Wi-Fi is not available on one of the devices.",
  "hub.link.timeout": "{name} did not answer in time.",
  "hub.promptLink": "To reach {name}, this computer leaves its Wi-Fi for a while.",
  "hub.remote.title": "Remote",
  "hub.remote.trackpad": "Trackpad",
  "hub.remote.keyboard": "Keyboard",
  "hub.remote.gamepad": "Gamepad",
  "hub.remote.connect": "Connect",
  "hub.remote.waiting": "Waiting for {name}…",
  "hub.remote.connected": "Controlling {name}.",
  "hub.remote.offline": "{name} is offline.",
  "hub.remote.strangers": "Only your own devices and friends can be controlled.",
  "hub.remote.declined": "{name} did not allow it.",
  "hub.remote.unavailable": "{name} cannot be controlled right now.",
  "hub.remote.full": "{name} is already controlled by too many devices.",
  "hub.remote.update": "Update GhostDesk on {name}.",
  "hub.remote.ended": "The connection to {name} ended.",
  "hub.remote.needAccessibility": "Turn on the GhostDesk accessibility service on {name}.",
  "hub.remote.needBluetooth": "Allow Bluetooth for GhostDesk on {name}.",
  "hub.remote.needUinput": "{name} does not allow GhostDesk to create input devices (/dev/uinput).",
  "hub.remote.untyped": "Characters that could not be typed on {name}: {count}",
  "hub.remote.noPointer": "{name} has no pointer.",
  "hub.av.title": "Sound & camera",
  "hub.cast.title": "Cast",
  "hub.cast.choose": "Choose a file",
  "hub.cast.link": "Link or file path",
  "hub.cast.devices": "Cast to",
  "hub.cast.cast": "Cast",
  "hub.cast.stop": "Stop",
  "hub.cast.play": "Play",
  "hub.cast.pause": "Pause",
  "hub.cast.seek": "Position",
  "hub.cast.back10": "-10 s",
  "hub.cast.forward10": "+10 s",
  "hub.cast.add": "Add this device",
  "hub.cast.remove": "Remove",
  "hub.cast.here": "Playing on this computer",
  "hub.cast.why.drm": "This service protects its videos. They cannot be cast.",
  "hub.cast.why.format": "That device cannot play this kind of file.",
  "hub.cast.why.off": "That device has this switched off.",
  "hub.cast.why.full": "Five devices at most.",
  "hub.cast.why.slow": "This needs a faster connection than Bluetooth.",
  "hub.cast.why.unpaired": "That device does not allow this computer.",
  "hub.cast.why.permission": "That device does not allow this.",
  "hub.cast.why.unavailable": "A cast cannot be shown there.",
  "hub.cast.why.invalid": "Update GhostDesk on that device.",
  "hub.cast.why.connection": "The connection was lost.",
  "hub.cast.why.refused": "That device refused.",
  "hub.cast.why.left": "The player was closed.",
  "hub.cast.state.opening": "Connecting",
  "hub.cast.state.waiting": "Waiting for the player",
  "hub.cast.state.loading": "Loading",
  "hub.cast.state.playing": "Playing",
  "hub.cast.state.paused": "Paused",
  "hub.cast.state.ended": "Finished",
  "hub.cast.state.lost": "Connection lost",
  "hub.av.speaker": "Use as speaker",
  "hub.av.speakerHint": "What this computer plays is heard on that device.",
  "hub.av.mic": "Use as microphone",
  "hub.av.micHint": "Apps on this computer can record with its microphone.",
  "hub.av.camera": "Use as webcam",
  "hub.av.cameraHint": "Apps on this computer can use its camera.",
  "hub.av.computerOnly": "A computer lends its speakers only, not its microphone or camera.",
  "hub.av.pairFirst": "Pair with this device or add it as a friend first.",
  "hub.av.offline": "This device is offline.",
  "hub.av.allow": "Allow it on {name}.",
  "hub.av.choose": "Choose 'GhostDesk: {name}' as camera in your app.",
  "hub.av.unavailable": "This does not work here or on that device.",
  "hub.av.declined": "The request was not allowed.",
  "hub.av.full": "That device is busy.",
  "hub.av.ended": "It ended.",
  "hub.av.mute": "Mute",
  "hub.av.unmute": "Unmute",
  "hub.av.volume": "Volume",
  "hub.av.all": "Send all sound there",
  "hub.av.torch": "Torch",
  "hub.av.useFront": "Use front camera",
  "hub.av.useBack": "Use back camera",
  "hub.av.playing": "{name} plays sound here",
  "hub.av.stop": "Stop",
  "hub.walkie.title": "Walkie-talkie",
  "hub.walkie.entryOn": "On",
  "hub.walkie.entryOff": "Off",
  "hub.folders.title": "Folders",
  "hub.folders.mine": "Shared by me",
  "hub.folders.count": "Shared folders: {count}",
  "hub.folders.share": "Share a folder",
  "hub.folders.stop": "Stop sharing",
  "hub.folders.noShares": "You share no folder yet.",
  "hub.folders.who": "Who can see it",
  "hub.folders.nobody": "Nobody can see this yet",
  "hub.folders.noDevices": "No paired devices or friends yet.",
  "hub.folders.may": "What they may do",
  "hub.folders.level.read": "Download only",
  "hub.folders.level.add": "Download and upload",
  "hub.folders.level.full": "Full",
  "hub.folders.levelHint.read": "They can look and download. Nothing here changes.",
  "hub.folders.levelHint.add": "They can also send files and make folders. Nothing is replaced or removed.",
  "hub.folders.levelHint.full": "They can also rename, replace and delete.",
  "hub.folders.root": "Shared folders",
  "hub.folders.path": "Path",
  "hub.folders.none": "Nothing is shared with this computer.",
  "hub.folders.empty": "This folder is empty.",
  "hub.folders.connecting": "Connecting…",
  "hub.folders.loading": "Loading…",
  "hub.folders.closed": "The connection ended.",
  "hub.folders.unpaired": "That device does not let this computer in.",
  "hub.folders.retry": "Try again",
  "hub.folders.busyOther": "Wait until the transfer with the other device has finished.",
  "hub.folders.folder": "Folder",
  "hub.folders.select": "Select {name}",
  "hub.folders.upload": "Upload",
  "hub.folders.mkdir": "New folder",
  "hub.folders.download": "Download",
  "hub.folders.rename": "Rename",
  "hub.folders.delete": "Delete",
  "hub.folders.deleteSelected": "Delete selected ({count})",
  "hub.folders.deleteTitle": "Delete these?",
  "hub.folders.deleteSure": "I understand that they are deleted for good.",
  "hub.folders.more": "Show more",
  "hub.folders.name": "Name",
  "hub.folders.save": "Save",
  "hub.folders.cancel": "Cancel",
  "hub.folders.choosing": "Choose in the window that opened.",
  "hub.folders.noDialog": "No file chooser was found. Install zenity or kdialog.",
  "hub.folders.sending": "Sending {name}",
  "hub.folders.getting": "Downloading {name}",
  "hub.folders.sent": "{name} was sent.",
  "hub.folders.got": "{name} is in Downloads.",
  "hub.folders.left": "{count} more to send",
  "hub.folders.cancelled": "Transfer cancelled.",
  "hub.folders.why.permission": "This is not allowed here.",
  "hub.folders.why.missing": "It is not there any more.",
  "hub.folders.why.exists": "That name is taken, or the folder is not empty.",
  "hub.folders.why.space": "Not enough free space.",
  "hub.folders.why.name": "That name cannot be used.",
  "hub.folders.why.busy": "A transfer is already running.",
  "hub.folders.why.storage": "The disk or the connection failed.",
  "hub.folders.why.many": "There are too many items.",
  "hub.walkie.off": "Turn it on to talk with your own devices and friends nearby.",
  "hub.walkie.reach": "Channels in reach",
  "hub.walkie.none": "No channel in reach.",
  "hub.walkie.owner": "Opened by {name}",
  "hub.walkie.count": "{count} in the channel",
  "hub.walkie.join": "Join",
  "hub.walkie.open": "Open a channel",
  "hub.walkie.name": "Channel name",
  "hub.walkie.callsign": "Callsign: {callsign}",
  "hub.walkie.members": "Members",
  "hub.walkie.you": "{callsign} (you)",
  "hub.walkie.invite": "Invite",
  "hub.walkie.nobody": "No device or friend is online.",
  "hub.walkie.leave": "Leave",
  "hub.walkie.joining": "Joining…",
  "hub.walkie.key": "Hold to talk",
  "hub.walkie.ready": "Ready. Hold the key or Space to talk.",
  "hub.walkie.asking": "Asking to speak…",
  "hub.walkie.air": "On air",
  "hub.walkie.left": "{seconds} s left",
  "hub.walkie.receiving": "{callsign} is speaking.",
  "hub.walkie.busy": "The channel is busy.",
  "hub.walkie.wait": "Wait a moment before you speak again.",
  "hub.walkie.unpaired": "This needs devices that are paired with each other.",
  "hub.walkie.kicked": "You were removed from the channel.",
  "hub.walkie.full": "The channel is full.",
  "hub.walkie.declined": "The request was not allowed.",
  "hub.walkie.ended": "The channel ended.",
  "hub.remote.noText": "{name} does not take typed text.",
  "hub.remote.noGamepad": "{name} cannot take a controller.",
  "hub.remote.up": "Up",
  "hub.remote.down": "Down",
  "hub.remote.left": "Left",
  "hub.remote.right": "Right",
  "hub.remote.ok": "OK",
  "hub.remote.back": "Back",
  "hub.remote.home": "Home",
  "hub.remote.menu": "Menu",
  "hub.remote.volumeUp": "Volume up",
  "hub.remote.volumeDown": "Volume down",
  "hub.remote.mute": "Mute",
  "hub.remote.previous": "Previous",
  "hub.remote.playPause": "Play or pause",
  "hub.remote.next": "Next",
  "hub.remote.padHint": "Tap to click, two fingers to right-click or scroll, tap then hold to drag.",
  "hub.remote.capture": "Capture mouse (Esc to leave)",
  "hub.remote.typeHere": "Type here",
  "hub.remote.typeHint": "What you type goes to the other device. Press Esc to leave the field.",
  "hub.remote.noController": "Connect a controller to this computer.",
  "hub.remote.controller": "Forwarding: {controller}",
  "hub.remote.stop": "Stop {name} controlling this computer",
};

const packs = Object.create(null);
const inFlight = new Map();
const listeners = new Set();
let localeOverride = null;
let currentLang = 'en';
let languageListenerBound = false;

function storageKey(lang) {
  return STORAGE_PREFIX + lang + '.' + I18N_VERSION;
}

function validatePack(obj) {
  if (!obj || typeof obj !== 'object' || Array.isArray(obj)) return null;
  const proto = Object.getPrototypeOf(obj);
  if (proto !== Object.prototype && proto !== null) return null;
  const out = Object.create(null);
  let count = 0;
  for (const [k, v] of Object.entries(obj)) {
    if (typeof v !== 'string') return null;
    if (!Object.prototype.hasOwnProperty.call(EN_DICT, k)) continue;
    out[k] = v;
    count++;
  }
  return count > 0 ? out : null;
}

function readCachedPack(lang) {
  try {
    if (typeof localStorage === 'undefined') return null;
    const key = storageKey(lang);
    const raw = localStorage.getItem(key);
    if (!raw) return null;
    const valid = validatePack(JSON.parse(raw));
    if (!valid) {
      localStorage.removeItem(key);
      return null;
    }
    return valid;
  } catch {
    return null;
  }
}

function writeCachedPack(lang, pack) {
  try {
    if (typeof localStorage === 'undefined') return;
    const prefix = STORAGE_PREFIX + lang + '.';
    const key = storageKey(lang);
    const stale = [];
    for (let i = 0; i < localStorage.length; i++) {
      const k = localStorage.key(i);
      if (k && k.startsWith(prefix) && k !== key) stale.push(k);
    }
    for (const k of stale) localStorage.removeItem(k);
    localStorage.setItem(key, JSON.stringify(pack));
  } catch {}
}

function resolveBaseUrl() {
  const custom = typeof globalThis !== 'undefined' ? globalThis.__GHOSTDESK_I18N_BASE__ : null;
  if (typeof custom === 'string' && custom.trim()) {
    return custom.trim().replace(/\/+$/, '');
  }
  return DEFAULT_BASE;
}

function resolveTimeoutMs() {
  const custom = typeof globalThis !== 'undefined' ? globalThis.__GHOSTDESK_I18N_TIMEOUT_MS__ : null;
  return Number.isFinite(custom) && custom > 0 ? custom : DEFAULT_FETCH_TIMEOUT_MS;
}

function fetchPack(lang) {
  if (typeof fetch !== 'function') return Promise.resolve(null);
  const existing = inFlight.get(lang);
  if (existing) return existing;
  // A language is two files: the viewer's strings, and under hub/ those of the local hub page.
  const file = '/' + encodeURIComponent(lang) + '.json?v=' + encodeURIComponent(I18N_VERSION);
  const urls = [resolveBaseUrl() + file, resolveBaseUrl() + '/hub' + file];
  const controller = typeof AbortController === 'function' ? new AbortController() : null;
  let timer = null;
  const promise = (async () => {
    try {
      if (controller) {
        timer = setTimeout(() => controller.abort(), resolveTimeoutMs());
      }
      const parts = await Promise.all(urls.map(async (url) => {
        const res = await fetch(url, controller ? { signal: controller.signal } : undefined);
        return res && res.ok ? validatePack(await res.json()) : null;
      }));
      return parts.every(Boolean) ? Object.assign(Object.create(null), ...parts) : null;
    } catch {
      return null;
    } finally {
      if (timer !== null) clearTimeout(timer);
      inFlight.delete(lang);
    }
  })();
  inFlight.set(lang, promise);
  return promise;
}

function matchSupportedLanguage(raw) {
  if (!raw || typeof raw !== 'string') return null;
  const s = raw.trim();
  if (!s) return null;
  if (SUPPORTED_SET.has(s)) return s;
  const lower = s.toLowerCase();
  if (lower.startsWith('zh')) {
    if (lower.includes('hant') || lower.includes('tw') || lower.includes('hk') || lower.includes('mo')) {
      return 'zh-Hant';
    }
    return 'zh-Hans';
  }
  const base = lower.split(/[-_]/)[0];
  return SUPPORTED_SET.has(base) ? base : null;
}

export function normalizeLanguage(raw) {
  return matchSupportedLanguage(raw) ?? 'en';
}

export function detectBrowserLanguage() {
  if (typeof navigator === 'undefined') return 'en';
  const list = Array.isArray(navigator.languages) && navigator.languages.length
    ? navigator.languages
    : (navigator.language ? [navigator.language] : []);
  for (const raw of list) {
    const matched = matchSupportedLanguage(raw);
    if (matched) return matched;
  }
  return 'en';
}

currentLang = detectBrowserLanguage();
if (currentLang !== 'en') {
  const cached = readCachedPack(currentLang);
  if (cached) packs[currentLang] = cached;
}

export function t(key, vars) {
  const table = packs[currentLang];
  let text = (table && table[key]) ?? (Object.prototype.hasOwnProperty.call(EN_DICT, key) ? EN_DICT[key] : key);
  if (vars) {
    for (const [k, v] of Object.entries(vars)) {
      text = text.replaceAll('{' + k + '}', String(v));
    }
  }
  return text;
}

const appliedText = new WeakMap();
const appliedTitle = new WeakMap();
const appliedPlaceholder = new WeakMap();
const appliedAria = new WeakMap();

export function applyDomI18n(root = document) {
  for (const el of root.querySelectorAll('[data-i18n]')) {
    if (appliedText.has(el) && el.textContent !== appliedText.get(el)) continue;
    const next = t(el.dataset.i18n);
    el.textContent = next;
    appliedText.set(el, next);
  }
  for (const el of root.querySelectorAll('[data-i18n-title]')) {
    if (appliedTitle.has(el) && el.title !== appliedTitle.get(el)) continue;
    const next = t(el.dataset.i18nTitle);
    el.title = next;
    appliedTitle.set(el, next);
  }
  for (const el of root.querySelectorAll('[data-i18n-placeholder]')) {
    if (appliedPlaceholder.has(el) && el.placeholder !== appliedPlaceholder.get(el)) continue;
    const next = t(el.dataset.i18nPlaceholder);
    el.placeholder = next;
    appliedPlaceholder.set(el, next);
  }
  for (const el of root.querySelectorAll('[data-i18n-aria]')) {
    const cur = typeof el.getAttribute === 'function' ? el.getAttribute('aria-label') : undefined;
    if (appliedAria.has(el) && cur !== undefined && cur !== appliedAria.get(el)) continue;
    const next = t(el.dataset.i18nAria);
    el.setAttribute('aria-label', next);
    appliedAria.set(el, next);
  }
}

export function getLanguage() {
  return currentLang;
}

export function onLanguageChange(fn) {
  listeners.add(fn);
  return () => listeners.delete(fn);
}

function notifyListeners(lang) {
  for (const fn of listeners) {
    try { fn(lang); } catch {}
  }
}

function applyDom(lang) {
  if (typeof document !== 'undefined') {
    document.documentElement.lang = lang;
    applyDomI18n(document);
  }
}

function applyTargetLanguage(next) {
  const prev = currentLang;
  currentLang = next;
  if (next === 'en') {
    applyDom('en');
    if (prev !== 'en') notifyListeners('en');
    return Promise.resolve(true);
  }
  if (!packs[next]) {
    const cached = readCachedPack(next);
    if (cached) packs[next] = cached;
  }
  if (packs[next]) {
    applyDom(next);
    if (prev !== next) notifyListeners(next);
    return Promise.resolve(true);
  }
  applyDom('en');
  if (prev !== next) notifyListeners(next);
  return fetchPack(next).then((pack) => {
    if (!pack) return false;
    packs[next] = pack;
    writeCachedPack(next, pack);
    if (currentLang !== next) return false;
    applyDom(next);
    notifyListeners(next);
    return true;
  });
}

export function setLocale(lang) {
  if (lang === null || lang === undefined || lang === '') {
    localeOverride = null;
    return applyTargetLanguage(detectBrowserLanguage());
  }
  localeOverride = normalizeLanguage(lang);
  return applyTargetLanguage(localeOverride);
}

export function initLanguage() {
  const apply = () => applyTargetLanguage(localeOverride || detectBrowserLanguage());
  const pending = apply();
  if (!languageListenerBound && typeof window !== 'undefined') {
    languageListenerBound = true;
    window.addEventListener('languagechange', () => {
      if (!localeOverride) apply();
    });
  }
  return pending;
}

export function localizeError(raw, code, status) {
  if (code === 'vdd-not-installed') {
    return "Virtual display isn't installed yet. Add it in GhostDesk on Windows.";
  }
  if (code === 'reverse-control') {
    return 'Another device is already controlling this host.';
  }
  if (code === 'session-locked') {
    return t('conn.sessionLocked');
  }
  const msg = typeof raw === 'string' ? raw.trim() : '';
  if (!msg) return status ? 'Request failed. Please try again.' : 'File upload failed.';
  if (/\bsha-?256\b/i.test(msg) || /\b[0-9a-f]{64}\b/i.test(msg)) {
    return 'Could not verify the downloaded file. Please try again.';
  }
  if (
    /\bhttp(?:\s+status(?:\s+code)?)?\s+\d{3}\b/i.test(msg) ||
    /\bstatus(?:\s+code)?\s*[:=]?\s*\d{3}\b/i.test(msg)
  ) {
    return 'The host could not complete the request. Please try again.';
  }
  const cleaned = msg
    .replace(/\s*\(\s*(?:-?\d+|0x[0-9a-f]+)\s*\)/gi, '')
    .replace(/\s+\./g, '.')
    .trim();
  if (
    !cleaned ||
    /\b(?:coregraphics|cgerror|kcgerror|osstatus|hresult|nserror|nscocoaerrordomain|errno)\b/i.test(cleaned) ||
    /\b0x[0-9a-f]{4,}\b/i.test(cleaned)
  ) {
    return 'The host could not complete the request. Please try again.';
  }
  return cleaned;
}

export function localizeUnexpectedResponse() {
  return 'Host returned an unexpected response.';
}
