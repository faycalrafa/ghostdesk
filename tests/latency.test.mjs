import test from 'node:test';
import assert from 'node:assert/strict';
import { createLatencyMeter } from '../web/latency.js';
import { delayShown } from '../web/overlay.js';

const report = (...rows) => new Map(rows.map((row, i) => [String(i), row]));
const video = (totalProcessingDelay, framesDecoded) => ({ type: 'inbound-rtp', kind: 'video', totalProcessingDelay, framesDecoded });
const audio = (jitterBufferDelay, jitterBufferEmittedCount) => ({ type: 'inbound-rtp', kind: 'audio', jitterBufferDelay, jitterBufferEmittedCount });
const playout = (totalPlayoutDelay, totalSamplesCount) => ({ type: 'media-playout', kind: 'audio', totalPlayoutDelay, totalSamplesCount });

test('video delay adds encoding, half the ping, buffering and decoding', () => {
  const meter = createLatencyMeter();
  meter.host({ totalEncodeTime: 1, framesEncoded: 100 }); // 10 ms a frame
  assert.equal(meter.sample(report(video(3, 100)), 20).videoMs, 10 + 10 + 30);
});

test('sound delay adds its packet, half the ping, buffering and the output device', () => {
  const meter = createLatencyMeter();
  const row = meter.sample(report(audio(14400, 48000), playout(9600, 48000)), 10);
  assert.equal(row.audioMs, 20 + 5 + 300 + 200);
});

test('each reading covers the last sample, not the whole session', () => {
  const meter = createLatencyMeter();
  meter.sample(report(audio(4800, 48000)), 0); // 100 ms
  assert.equal(meter.sample(report(audio(4800 + 38400, 96000)), 0).audioMs, 20 + 800);
});

test('a still screen keeps its last delay; a new session does not', () => {
  const meter = createLatencyMeter();
  assert.equal(meter.sample(report(video(3, 100)), 0).videoMs, 30);
  assert.equal(meter.sample(report(video(3, 100)), 0).videoMs, 30);
  meter.reset();
  assert.deepEqual(meter.sample(report(), 0), { videoMs: null, audioMs: null });
});

test('browsers without processing time fall back to buffer plus decode', () => {
  const row = { type: 'inbound-rtp', kind: 'video', jitterBufferDelay: 4, jitterBufferEmittedCount: 100, totalDecodeTime: 0.5, framesDecoded: 100 };
  assert.equal(createLatencyMeter().sample(report(row), 0).videoMs, 45);
});

test('the dock shows the slower of picture and sound', () => {
  assert.equal(delayShown({ videoMs: 60, audioMs: 800 }), 800);
  assert.equal(delayShown({ videoMs: 60, audioMs: null }), 60);
  assert.equal(delayShown({ videoMs: null, audioMs: null }), null);
});
