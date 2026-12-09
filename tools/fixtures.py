#!/usr/bin/env python3
"""Deterministic stereo experiments. Requires Python 3 and NumPy."""
import argparse
import json
import wave
from pathlib import Path

import numpy as np

RATE = 24000


def pan(x, position):
    angle = (position + 1) * np.pi / 4
    return np.column_stack([x * np.cos(angle), x * np.sin(angle)])


def delay(x, seconds):
    offset = round(seconds * RATE)
    y = np.zeros_like(x)
    if 0 < offset < len(x):
        y[offset:] = x[:-offset]
    return y


def room(x, wet=0.65, decay=0.19, seed=31):
    rng = np.random.default_rng(seed)
    late = np.zeros_like(x)
    for tap in np.linspace(.017, .75, 52):
        offset = tap + rng.uniform(-.004, .004)
        gains = rng.choice([-1, 1], 2) * np.exp(-tap / decay) * .29
        late += delay(x, offset) * gains
    return x + wet * late


def normalise_rms(x, target):
    return x * (target / max(np.sqrt(np.mean(x*x)), 1e-12))


def save(path, x):
    # Use one fixed PCM scale where possible to preserve comparisons of level.
    scale = min(1, .96 / max(1e-12, np.max(np.abs(x))))
    pcm = np.round(x * scale * 32767).astype('<i2')
    with wave.open(str(path), 'wb') as out:
        out.setparams((2, 2, RATE, 0, 'NONE', ''))
        out.writeframes(pcm.tobytes())
    return {'pcm_gain': float(scale), 'channel_rms': np.sqrt(np.mean((x*scale)**2, axis=0)).tolist()}


def reference():
    t = np.arange(RATE * 12) / RATE
    beat = .375
    steps = np.floor(t/beat).astype(int)
    phase = np.mod(t, beat)
    notes = np.array([220, 261.63, 329.63, 392, 293.66, 329.63, 246.94, 293.66])
    f = notes[steps % len(notes)]
    pluck = (.15*np.sin(2*np.pi*f*phase) + .047*np.sin(4*np.pi*f*phase)) * np.exp(-phase*8)
    pluck *= np.minimum(1, phase/.006)
    dry = pan(pluck, -.52)
    arp = dry + .6*delay(dry[:, ::-1], beat*.75)
    bass = .21 * np.sin(2*np.pi*(notes[(steps//4*2) % 8]/4)*np.mod(t,beat*4))
    bass *= np.minimum(1,np.mod(t,beat*4)/.02)*np.minimum(1,(beat*4-np.mod(t,beat*4))/.08)
    pad = np.zeros((len(t),2))
    for channel, detune in enumerate([.997,1.003]):
        for freq in [440, 523.25, 659.25]:
            pad[:,channel] += .043*np.sin(2*np.pi*freq*detune*t)
    rng = np.random.default_rng(42)
    hat = np.diff(rng.normal(size=len(t)+1))*.027*np.exp(-np.mod(t,beat/2)*70)
    kick = .19*np.sin(2*np.pi*47*phase + 3.5*(1-np.exp(-phase*27))) * np.exp(-phase*14)
    stereo = arp + room(pad,.55) + pan(bass+kick,0) + pan(hat,.62)
    return stereo * (np.minimum(1,t/.04)*np.minimum(1,(12-t)/.45))[:,None]


def suite(dest):
    dest.mkdir(parents=True,exist_ok=True)
    t = np.arange(RATE*4)/RATE
    env = np.maximum(0,np.sin(np.pi*np.minimum(1,np.mod(t,.8)/.33)))**1.5
    def tone(hz):
        return .23*np.sin(2*np.pi*hz*t)*env
    body = tone(440) + .28*tone(880)
    src = pan(body,0)
    wet = room(src,1.2)
    rms = np.sqrt(np.mean(src**2))
    multi = pan(tone(110) + .7*tone(660) + .5*tone(4800),0)
    left = pan(tone(400),-.85) + pan(tone(620),-.25)
    right = left[:,::-1]
    rng = np.random.default_rng(123)
    noise = .11*rng.normal(size=(len(t),2))*env[:,None]
    index = np.arange(len(t)) - RATE*(.09+.012*np.sin(2*np.pi*.64*t))
    mod = np.column_stack([np.interp(index,np.arange(len(t)),ch,left=0) for ch in src.T])
    overlaps = pan(body,-.55) + room(pan(tone(445),.55),1.5)
    shared = pan(body,-.6)+pan(tone(554),.5)+pan(tone(196),0)
    cases = [
        ('01-centre',src,'Dry dual mono, centred. Spectral peaks at 440 and 880 Hz.'),
        ('02-hard-left',pan(body,-1),'Same source, left channel only.'),
        ('03-reverb-ramp',np.concatenate([room(src,w) for w in [0,.4,.8,1.4]]),'Four identical phrases. Wet gain 0, 0.4, 0.8, 1.4.'),
        ('04-rms-matched',np.concatenate([src,normalise_rms(wet,rms)]),'Dry then wet, equal broadband RMS.'),
        ('05-level-steps',np.concatenate([src,src*.5,src*.25]),'Identical source at 0, -6.02, -12.04 dB.'),
        ('06-low-loss',np.concatenate([multi,multi-pan(.85*tone(110),0)]),'Only the 110 Hz component attenuated.'),
        ('07-high-loss',np.concatenate([multi,multi-pan(.44*tone(4800),0)]),'Only the 4800 Hz component attenuated.'),
        ('08-dry-registers',pan(tone(110),-.45)+pan(tone(1760),.45),'Two dry registers, same gain and envelope.'),
        ('09-wide',noise,'Independent broadband left and right noise.'),
        ('10-partial-width',np.concatenate([left,right]),'Two left positions followed by their right mirrors.'),
        ('11-bandwidth',np.concatenate([src,pan(noise[:,0],0)]),'Tonal then broadband, both centred.'),
        ('12-overlapping-wet-dry',overlaps,'Dry 440 Hz left and reflected 445 Hz right.'),
        ('13-shared-room',room(shared,1.1),'Three panned sources through the same stereo tap sequence.'),
        ('14-stereo-echo',pan(body,-.65)+.55*delay(pan(body,.65),.18),'180 ms opposite-side echo.'),
        ('15-modulated-delay',src+.6*mod,'Delay of 90 ms with ±12 ms sinusoidal modulation.'),
        ('16-room-mic',room(normalise_rms(shared,.055),1.85,.33),'Synthetic room microphone proxy, long early/late tap sequence.'),
        ('17-dense-mix',reference(),'Bass, percussion, stereo pad and echoed arpeggio.'),
        ('18-similar-spectra',pan(tone(440),-.8)+pan(tone(475),.8),'Nearby fundamentals, opposite pan.'),
        ('19-same-position',pan(tone(245)+tone(1840),.42),'Separated registers, identical pan.'),
        ('20-transients',noise*(np.mod(t,.12)<.018)[:,None],'18 ms gated noise bursts at 120 ms intervals.')]
    manifest={}
    for name,x,notes in cases:
        manifest[name]={'description':notes,'seconds':len(x)/RATE,**save(dest/(name+'.wav'),x)}
    (dest/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--reference',type=Path,help='write the bundled listening example as WAV')
    parser.add_argument('--suite',type=Path,help='write the 20 validation fixtures and manifest')
    args=parser.parse_args()
    if not args.reference and not args.suite:
        parser.error('select --reference or --suite')
    if args.reference:
        save(args.reference,reference())
    if args.suite:
        suite(args.suite)
