import { createRoot } from 'react-dom/client';

import '../../../web/tokens.css';
import '../../../web/ghost.css';
import './theme/base.css';
import './theme/parts.css';
import './theme/dialogs.css';
import './shell/shell.css';
import './devices/devices.css';
import '../../../web/gamepad.css';
import '../../../web/pad/pad.css';
import './remote/remote.css';
import './screen/screen.css';
import './chat/chat.css';
import './folders/folders.css';
import './av/media.css';
import './walkie/walkie.css';
import './call/call.css';
import './live/live.css';
import './settings/settings.css';
import { App } from './App.tsx';
import { initWords } from './i18n.ts';

await initWords();
createRoot(document.getElementById('root')!).render(<App />);
