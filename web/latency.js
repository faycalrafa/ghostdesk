// Delay from host to viewer, summed from what WebRTC and the host measure.
// The ping alone misses buffering, decoding and sound output, which are most of it.

// The host sends sound in 20 ms packets, so the oldest sample waits that long.
const AUDIO_PACKET_MS = 20;

// Average of a running total over the last sample, or over the session on the first one.
function average(now, prev, totalKey, countKey) {
  let total = now?.[totalKey];
  let count = now?.[countKey];
  if (!Number.isFinite(total) || !Number.isFinite(count)) return null;
  if (prev && count >= prev[countKey] && total >= prev[totalKey]) {
    total -= prev[totalKey];
    count -= prev[countKey];
  }
  return count > 0 ? (total * 1000) / count : null;
}

export function createLatencyMeter() {
  let prev = {};
  let prevHost = null;
  let encodeMs = 0;
  let last = { videoMs: null, audioMs: null };
  return {
    reset() {
      prev = {};
      prevHost = null;
      encodeMs = 0;
      last = { videoMs: null, audioMs: null };
    },
    // record: /api/sessions/<id>/stats
    host(record) {
      const ms = average(record, prevHost, 'totalEncodeTime', 'framesEncoded');
      if (ms !== null) encodeMs = ms;
      prevHost = record;
    },
    sample(report, rttMs) {
      const now = {};
      for (const s of report.values()) {
        if (s.type === 'inbound-rtp' && s.kind === 'video') now.video = s;
        if (s.type === 'inbound-rtp' && s.kind === 'audio') now.audio = s;
        if (s.type === 'media-playout') now.playout = s;
      }
      const network = Number.isFinite(rttMs) ? rttMs / 2 : 0;

      // Processing time runs from the first packet to the decoded frame, buffer included.
      let video = average(now.video, prev.video, 'totalProcessingDelay', 'framesDecoded');
      if (video === null && !Number.isFinite(now.video?.totalProcessingDelay)) {
        const buffer = average(now.video, prev.video, 'jitterBufferDelay', 'jitterBufferEmittedCount');
        const decode = average(now.video, prev.video, 'totalDecodeTime', 'framesDecoded');
        if (buffer !== null) video = buffer + (decode ?? 0);
      }
      const buffered = average(now.audio, prev.audio, 'jitterBufferDelay', 'jitterBufferEmittedCount');
      const playout = average(now.playout, prev.playout, 'totalPlayoutDelay', 'totalSamplesCount');
      prev = now;

      // A still screen sends no new frame to measure, so the last value stays.
      last = {
        videoMs: video !== null ? Math.round(encodeMs + network + video) : now.video ? last.videoMs : null,
        audioMs: buffered !== null ? Math.round(AUDIO_PACKET_MS + network + buffered + (playout ?? 0)) : null,
      };
      return last;
    },
  };
}
