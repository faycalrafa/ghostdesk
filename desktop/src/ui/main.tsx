import { createRoot } from 'react-dom/client';

import '../../../web/tokens.css';
import '../../../web/ghost.css';
import './theme/base.css';
import './theme/parts.css';
import './theme/dialogs.css';
import './shell/shell.css';
import './devices/devices.css';
import { App } from './App.tsx';
import { initWords } from './i18n.ts';

await initWords();
createRoot(document.getElementById('root')!).render(<App />);
