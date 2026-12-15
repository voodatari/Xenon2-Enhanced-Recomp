"""Plays the replays listed in tests/replays/verified.txt and compares the hashes of the picture and of the audio
with the recorded ones (tests/replays/NAME.hashes).

usage: python tests/run_replays.py --exe build/Xenon2.exe --assets ASSETS --data-dir DATA [--record] [NAME ...]

ASSETS is a folder with the imported game (manifest.txt, game_0400.bin, disc2.bin and intro.bin) and DATA a data folder
whose cache holds the translated game: both come from your own disks (`Xenon2.exe --prepare`). Nothing of them is
stored in this repository. --record writes the hashes instead of checking them."""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent / 'replays'
HASH = re.compile(r'^(frame|audio)hash \d+ [0-9a-f]+$')


def hashes(text):
    return [line for line in text.splitlines() if HASH.match(line)]


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('--exe', required=True)
    ap.add_argument('--assets', required=True)
    ap.add_argument('--data-dir', required=True)
    ap.add_argument('--record', action='store_true')
    ap.add_argument('names', nargs='*')
    args = ap.parse_args()
    args.exe = str(Path(args.exe).resolve())
    args.assets = str(Path(args.assets).resolve())
    args.data_dir = str(Path(args.data_dir).resolve())
    listed = [line.split() for line in (HERE / 'verified.txt').read_text().splitlines() if line and line[0] != '#']
    todo = [(n, int(f)) for n, f in listed if not args.names or n in args.names]
    env = dict(os.environ, ASTRA_HIDDEN='1')
    failed = 0
    for name, frames in todo:
        done = subprocess.run([args.exe, '--headless', '--assets', args.assets, '--data-dir', args.data_dir,
                               '--input-script', str(HERE / (name + '.txt')), '--frames', str(frames),
                               '--hash-every', '100', '--audio-hash'], capture_output=True, text=True, env=env)
        got = hashes(done.stdout)
        recorded = HERE / (name + '.hashes')
        if args.record:
            recorded.write_text('\n'.join(got) + '\n')
            print(f'{name}: recorded {len(got)} hashes')
        elif got and got == hashes(recorded.read_text()):
            print(f'{name}: ok ({frames} frames)')
        else:
            failed += 1
            print(f'{name}: DIFFERENT (exit {done.returncode}, {len(got)} hashes)')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
