import type { Presence } from './Row.tsx';

/** The first sign of a name, as one grapheme: an emoji or a letter with its marks stays whole. */
export function initial(name: string): string {
  const [first] = new Intl.Segmenter().segment(name.trim());
  return first?.segment.toLocaleUpperCase() ?? '';
}

/** A person in a chat. The name stands beside it, so the letter says nothing of its own. */
export function Avatar({ name, presence }: { name: string; presence?: Presence }) {
  return (
    <span className="avatar">
      <span aria-hidden="true">{initial(name)}</span>
      {presence && <span className={`presence ${presence}`} />}
    </span>
  );
}
