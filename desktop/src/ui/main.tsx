import { createRoot } from 'react-dom/client';

import '../../../web/tokens.css';
import '../../../web/ghost.css';
import './shell/start.css';
import { App } from './App.tsx';

createRoot(document.getElementById('root')!).render(<App />);
