# a made up motion sensor in /tmp/accel. Like a real one it says a few things while it is moved and nothing at rest
import os, struct
ways = {'normal': (0, -1000, 0), 'left-up': (870, 80, -100), 'bottom-up': (0, 980, -60), 'right-up': (-1000, 0, 0), 'flat': (0, 0, -1000), 'zeros': (0, 0, 0)}
pack = lambda way: struct.pack('<hxxhxxhxx', *ways[way])
def say(way, times=3): os.write(pipe, pack(way) * times)
def start():
    global pipe
    d = '/tmp/accel.new'; [os.makedirs(f'{d}/{n}') for n in ('scan_elements', 'buffer')]
    files = {'in_accel_scale': '0.009806650', 'in_accel_offset': '0', 'buffer/enable': '1', 'buffer/length': '128', 'scan_elements/in_timestamp_en': '0', 'scan_elements/in_timestamp_index': '3', 'scan_elements/in_timestamp_type': 'le:s64/64>>0'}
    for i, c in enumerate('xyz'): files |= {f'scan_elements/in_accel_{c}_en': '1', f'scan_elements/in_accel_{c}_index': str(i), f'scan_elements/in_accel_{c}_type': 'le:s16/32>>0'}
    for n, v in files.items(): open(f'{d}/{n}', 'w').write(v + '\n')
    os.mkfifo(d + '/dev-node'); os.chmod(d + '/dev-node', 0o666); pipe = os.open(d + '/dev-node', os.O_RDWR)
    # full of what was long ago, nothing newer fitted in: it must not count
    say('bottom-up', 128); os.rename(d, '/tmp/accel')
