import { useEffect, useRef, useState } from 'react';

import type { AskWhat, Chat, ChatMessage } from '../../shared/api.ts';
import { act, quietly } from '../act.ts';
import { control } from '../devices/DevicePage.tsx';
import type { Known } from '../devices/deviceModel.ts';
import { t } from '../i18n.ts';
import { useNav } from '../nav.ts';
import { IconButton } from '../parts/Button.tsx';
import { Dialog } from '../parts/Dialog.tsx';
import { Icon } from '../parts/Icon.tsx';
import type { IconName } from '../parts/Icon.tsx';
import { Popover } from '../parts/Popover.tsx';
import { Choice } from '../parts/Switch.tsx';
import { COUNT_FROM, TEXT_MAX, lengthText, shownName } from '../web.ts';
import { Quote } from './Bubble.tsx';
import { EmojiPicker } from './EmojiPicker.tsx';
import { sendFiles } from './photo.ts';

const drafts = new Map<string, string>(); // for as long as the window lives

const ASKS: [what: AskWhat, icon: IconName, words: string][] = [
  ['control', 'control', 'desk.askControlTheirs'],
  ['screen', 'screen', 'desk.askScreenTheirs'],
  ['folders', 'folder', 'desk.askFoldersTheirs'],
];
/** The devices that can be asked for `what`: a stranger for nothing, and only a computer to be controlled. */
export const fitting = (devices: Known[], what: AskWhat): Known[] => devices.filter((device) =>
  device.online && !device.removed && device.relation !== 'stranger' && (what !== 'control' || device.type !== 'phone'));

function WhichDevice({ title, devices, onClose, onPick }: { title: string; devices: Known[]; onClose: () => void; onPick: (device: Known) => void }) {
  const [chosen, setChosen] = useState(devices[0]!.id);
  return (
    <Dialog
      title={title} confirm={t('hub.chat.send')} onClose={onClose}
      onConfirm={() => { onClose(); const device = devices.find((entry) => entry.id === chosen); if (device) onPick(device); }}
    >
      <Choice name={title} value={chosen} onChange={setChosen} options={devices.map((device) => ({ value: device.id, label: shownName(device.name) }))} />
    </Dialog>
  );
}

interface ComposerProps {
  id: string; name: string; blocked: boolean;
  /** Whether the other app knows photos, files and voice. */
  full: boolean;
  /** The contact's devices in reach. */
  devices: Known[];
  chat: Chat | undefined; quote: ChatMessage | undefined; onQuoteEnd: () => void;
}

function Recording({ id, ms }: { id: string; ms: number }) {
  return (
    <div className="composer recording">
      <span className="recordDot" />
      <span className="recordTime" role="timer" aria-label={t('desk.recordVoice')}>{lengthText(ms)}</span>
      <IconButton icon="trash" label={t('desk.throwAway')} onClick={() => void act('chatRecord', id, false, false)} />
      <button type="button" className="composerSend" aria-label={t('hub.chat.send')} title={t('hub.chat.send')} onClick={() => void act('chatRecord', id, false, true)}>
        <Icon name="arrowUp" size={18} />
      </button>
    </div>
  );
}

export function Composer({ id, name, blocked, full, devices, chat, quote, onQuoteEnd }: ComposerProps) {
  const { go } = useNav();
  const [choosing, setChoosing] = useState<AskWhat | ''>('');
  const [text, setText] = useState(() => drafts.get(id) ?? '');
  const [sending, setSending] = useState(false);
  const [box, setBox] = useState<'' | 'attach' | 'emoji'>('');
  const field = useRef<HTMLTextAreaElement>(null);
  const picker = useRef<HTMLInputElement>(null);
  const asFile = useRef<HTMLInputElement>(null);
  const recording = chat?.recording?.id === id ? chat.recording : null;
  const length = [...text].length;
  const ready = Boolean(text.trim()) && length <= TEXT_MAX && !blocked && !sending;
  const voice = full && !blocked && Boolean(chat?.voice) && !text;
  useEffect(() => { drafts.set(id, text); }, [id, text]);
  useEffect(() => { if (window.matchMedia('(min-width: 720px)').matches) field.current?.focus(); }, []);
  useEffect(() => { if (quote) field.current?.focus(); }, [quote]);
  const open = useRef(false);
  open.current = recording !== null;
  // The microphone does not stay open behind a conversation that was left.
  useEffect(() => () => { if (open.current) quietly('chatRecord', id, false, false); }, [id]);

  async function send() {
    if (!ready) return;
    setSending(true);
    if (await act('chatSend', id, text, ...(quote ? [quote.id] : []))) {
      setText((now) => (now === text ? '' : now));
      onQuoteEnd();
    }
    setSending(false);
    field.current?.focus();
  }
  function insert(emoji: string) {
    const at = field.current;
    const from = at?.selectionStart ?? text.length;
    setText(text.slice(0, from) + emoji + text.slice(at?.selectionEnd ?? from));
    setBox('');
    at?.focus();
  }
  /** Says it in the chat, then makes the request as the device's page does, with its rights and questions. */
  async function ask(what: AskWhat, device: Known) {
    if (!await act('chatAsk', id, what)) return;
    if (what === 'control') void control(device);
    else if (what === 'screen') go({ tab: 'devices', device: device.id, view: 'screen' });
    else go({ tab: 'folders', folder: device.id });
  }
  function choose(what: AskWhat) {
    setBox('');
    const able = fitting(devices, what);
    if (able.length > 1) setChoosing(what);
    else if (able[0]) void ask(what, able[0]);
  }

  if (recording) return <Recording id={id} ms={recording.ms} />;
  return (
    <>
      {quote && (
        <div className="composerQuote">
          <Quote message={quote} name={name} />
          <IconButton icon="close" label={t('desk.close')} onClick={onQuoteEnd} />
        </div>
      )}
      <form className="composer" onSubmit={(event) => { event.preventDefault(); void send(); }}>
        {full && (
          <div className="menuPlace attachPlace">
            <IconButton icon="attach" label={t('desk.attach')} aria-haspopup="menu" aria-expanded={box === 'attach'} disabled={blocked} onClick={() => setBox(box === 'attach' ? '' : 'attach')} />
            {box === 'attach' && (
              <Popover label={t('desk.attach')} onClose={() => setBox('')}>
                <button type="button" role="menuitem" className="menuItem" onClick={() => { setBox(''); picker.current?.click(); }}>
                  <Icon name="photo" size={18} />
                  <span>{t('desk.photo')}</span>
                </button>
                <button type="button" role="menuitem" className="menuItem" onClick={() => { setBox(''); asFile.current?.click(); }}>
                  <Icon name="file" size={18} />
                  <span>{t('desk.sendAsFile')}</span>
                </button>
                {ASKS.map(([what, icon, words]) => fitting(devices, what).length > 0 && (
                  <button key={what} type="button" role="menuitem" className="menuItem" onClick={() => choose(what)}>
                    <Icon name={icon} size={18} />
                    <span>{t(words)}</span>
                  </button>
                ))}
              </Popover>
            )}
            <input
              ref={picker} type="file" accept="image/*" multiple hidden
              onChange={({ currentTarget }) => {
                const files = [...currentTarget.files ?? []];
                currentTarget.value = '';
                void sendFiles(id, files);
              }}
            />
            <input
              ref={asFile} type="file" multiple hidden
              onChange={({ currentTarget }) => {
                const files = [...currentTarget.files ?? []];
                currentTarget.value = '';
                void sendFiles(id, files, true);
              }}
            />
          </div>
        )}
        <textarea
          ref={field} className="composerField" rows={1} value={text} disabled={blocked} placeholder={t('hub.chat.placeholder')} aria-label={t('hub.chat.placeholder')}
          onChange={(event) => setText(event.target.value)}
          onPaste={(event) => {
            const files = [...event.clipboardData.files];
            if (!files.length || !full || blocked) return;
            event.preventDefault();
            void sendFiles(id, files);
          }}
          onKeyDown={(event) => {
            if (event.key === 'Escape' && quote) onQuoteEnd();
            if (event.key !== 'Enter' || event.shiftKey || event.nativeEvent.isComposing) return;
            event.preventDefault();
            void send();
          }}
        />
        {length >= COUNT_FROM && <span className={length > TEXT_MAX ? 'composerCount over' : 'composerCount'}>{t('hub.chat.count', { count: length, max: TEXT_MAX })}</span>}
        <div className="menuPlace emojiPlace">
          <IconButton icon="smile" label={t('desk.emoji')} aria-haspopup="dialog" aria-expanded={box === 'emoji'} disabled={blocked} onClick={() => setBox(box === 'emoji' ? '' : 'emoji')} />
          {box === 'emoji' && <EmojiPicker onPick={insert} onClose={() => setBox('')} />}
        </div>
        {voice ? (
          <button key="mic" type="button" className="composerSend mic" aria-label={t('desk.recordVoice')} title={t('desk.recordVoice')} onClick={() => void act('chatRecord', id, true, false)}>
            <Icon name="mic" size={18} />
          </button>
        ) : (
          <button key="send" type="submit" className="composerSend" aria-label={t('hub.chat.send')} title={t('hub.chat.send')} disabled={!ready}>
            <Icon name="arrowUp" size={18} />
          </button>
        )}
      </form>
      {choosing && fitting(devices, choosing).length > 0 && (
        <WhichDevice
          title={t(ASKS.find(([what]) => what === choosing)![2])} devices={fitting(devices, choosing)}
          onClose={() => setChoosing('')} onPick={(device) => void ask(choosing, device)}
        />
      )}
    </>
  );
}
