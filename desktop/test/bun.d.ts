// The few parts of Bun that are used here; its own types would be one more package.
declare module 'bun:test' {
  interface Matchers {
    not: Matchers;
    toBe(value: unknown): void;
    toEqual(value: unknown): void;
    toThrow(message?: string): void;
    toContain(value: unknown): void;
    toMatch(pattern: RegExp): void;
    toHaveLength(length: number): void;
    toBeInstanceOf(type: unknown): void;
    toBeNull(): void;
    toBeLessThan(value: number): void;
    toBeGreaterThan(value: number): void;
  }
  export function test(name: string, run: () => void | Promise<void>): void;
  export function expect(value: unknown, message?: string): Matchers;
  export function beforeEach(run: () => void | Promise<void>): void;
  export function afterEach(run: () => void | Promise<void>): void;
}

declare const Bun: {
  build(options: {
    entrypoints: string[]; outdir: string; target: 'node' | 'browser'; format: 'cjs' | 'esm'; external?: string[];
    minify?: boolean; naming?: string | { entry?: string; asset?: string; chunk?: string }; define?: Record<string, string>;
    sourcemap?: 'none' | 'linked';
  }): Promise<{ success: boolean; logs: unknown[]; outputs: { path: string; kind: string }[] }>;
};
