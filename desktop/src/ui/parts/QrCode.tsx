const PAPER = '#fff'; // ui-exception: scanners need black on white in both themes
const INK = '#000'; // ui-exception: the same

/** A QR code from its rows of 0 and 1, with the quiet zone that scanners need. Black on white in both themes. */
export function QrCode({ rows, label, size = 220 }: { rows: string[]; label: string; size?: number }) {
  const zone = 4;
  const box = rows.length + 2 * zone;
  const dark = rows.flatMap((row, y) => [...row].map((module, x) => (module === '1' ? `M${x + zone} ${y + zone}h1v1h-1z` : ''))).join('');
  return (
    <svg className="qrCode" width={size} height={size} viewBox={`0 0 ${box} ${box}`} role="img" aria-label={label} shapeRendering="crispEdges">
      <rect width={box} height={box} fill={PAPER} />
      <path d={dark} fill={INK} />
    </svg>
  );
}
