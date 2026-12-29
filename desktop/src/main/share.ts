// Choosing a screen or window to share: kept once for the next display media request.

import type { ShareKind, ShareSource } from '../shared/api.ts';

const KEEP_MS = 10_000;

export interface CapturerSource {
  id: string;
  name: string;
  thumbnail: { toDataURL: () => string };
}

export interface ShareDeps {
  getSources: (opts: { types: ShareKind[]; thumbnailSize: { width: number; height: number } }) => Promise<CapturerSource[]>;
  ownId?: () => string;
  now?: () => number;
}

export class ShareChoice {
  private kept = new Map<string, CapturerSource>();
  private chosen: { source: CapturerSource; until: number } | null = null;
  private readonly ownId: () => string;
  private readonly now: () => number;

  constructor(private readonly deps: ShareDeps) {
    this.ownId = deps.ownId ?? (() => '');
    this.now = deps.now ?? Date.now;
  }

  async sources(kind: ShareKind): Promise<ShareSource[]> {
    const raw = await this.deps.getSources({ types: [kind], thumbnailSize: { width: 320, height: 200 } });
    const own = this.ownId();
    const list = own ? raw.filter((s) => s.id !== own) : raw;
    this.kept.clear();
    for (const source of list) this.kept.set(source.id, source);
    return list.map((source) => ({ id: source.id, name: source.name, picture: source.thumbnail.toDataURL() }));
  }

  choose(id: string): boolean {
    const source = this.kept.get(id);
    if (!source) {
      this.chosen = null;
      return false;
    }
    this.chosen = { source, until: this.now() + KEEP_MS };
    return true;
  }

  take(): CapturerSource | null {
    const current = this.chosen;
    this.chosen = null;
    if (!current || this.now() > current.until) return null;
    return current.source;
  }
}
