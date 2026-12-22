import argparse
import binascii
import secrets
import time

from PIL import Image


SIZE = (792, 272)
FRAME_BYTES = SIZE[0] * SIZE[1] // 8


def receive(port, tag):
    deadline = time.monotonic() + 15
    pixels = bytearray()
    prefix = b'@' + tag + b' '
    pending = b''
    while time.monotonic() < deadline:
        *lines, pending = (pending + port.read(512)).split(b'\n')
        pending = pending[-256:]
        for line in lines:
            _, marker, payload = line.partition(prefix)
            if not marker:
                continue
            payload = payload.rstrip(b'\r')
            if payload == b'unavailable':
                raise ValueError('No shareable screen available')
            offset, _, data = payload.partition(b' ')
            if offset == b'end':
                if len(pixels) != FRAME_BYTES or data != b'%08x' % binascii.crc32(pixels):
                    raise ValueError('Incomplete screenshot or checksum mismatch')
                return bytes(pixels)
            if offset != b'%05d' % len(pixels) or len(data) != 96 or len(pixels) >= FRAME_BYTES:
                raise ValueError('Invalid screenshot offset or length')
            pixels.extend(binascii.unhexlify(data))
    raise TimeoutError('Screenshot timed out; exit Wi-Fi setup, check USB and development firmware, then retry')


def capture(port, device, output):
    port.port = device
    port.open()
    try:
        port.rts = False
        port.dtr = False
        tag = secrets.token_hex(4).encode('ascii')
        port.write(b'\nPNG ' + tag + b'\n')
        pixels = receive(port, tag)
    finally:
        port.close()
    Image.frombytes('1', SIZE, pixels, 'raw', '1;I').save(output, 'PNG')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description='Save a development Dashboard screenshot')
    parser.add_argument('device')
    parser.add_argument('output')
    args = parser.parse_args()
    try:
        import serial
    except ImportError:
        parser.error('Install pyserial to capture over USB')
    try:
        capture(serial.Serial(baudrate=115200, timeout=0.1, write_timeout=1), args.device, args.output)
    except (OSError, ValueError) as error:
        parser.exit(1, f'{error}\n')
