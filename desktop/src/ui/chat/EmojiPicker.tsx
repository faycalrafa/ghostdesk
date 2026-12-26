import groups from '../../../../web/emoji.json';
import { t } from '../i18n.ts';
import { Popover } from '../parts/Popover.tsx';

const COLUMNS = 7;

export function EmojiPicker({ onPick, onClose }: { onPick: (emoji: string) => void; onClose: () => void }) {
  return (
    <Popover label={t('desk.emoji')} className="emojiPicker" role="dialog" columns={COLUMNS} onClose={onClose}>
      {groups.map((group) => (
        <div key={group.id} className="emojiGroup">
          {group.list.map((emoji) => <button key={emoji} type="button" className="emojiKey" onClick={() => onPick(emoji)}>{emoji}</button>)}
        </div>
      ))}
    </Popover>
  );
}
