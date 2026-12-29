"""lists strips of window background that a partial redraw of Files left on the paper: stray.py PICTURE..."""
import subprocess, sys
W, H, X, Y = 560, 375, 825, 347
bad = 0
for name in sys.argv[1:]:
    d = subprocess.run(['ffmpeg', '-v', 'error', '-i', name, '-vf', f'crop={W}:{H}:{X}:{Y}', '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'], capture_output=True, check=True).stdout
    px = lambda x, y: d[(y * W + x) * 3:(y * W + x) * 3 + 3]
    n = 0
    # the selection's shade is a little darker, and paper lies on neither side of it at once this narrow
    for y in range(H):
        for x in range(W): n += px(x, y) == b'\xed\xed\xed'
    print(name, n); bad += n > 60
sys.exit(bad > 0)
