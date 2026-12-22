import io
import subprocess
import sys
import unittest
from unittest.mock import Mock, patch

from PIL import Image
from screenshot import capture


class CaptureTest(unittest.TestCase):
    def simulate(self, change=lambda response: response):
        events = []
        class Port(Mock):
            def __setattr__(self, name, value):
                if name in ('rts', 'dtr'):
                    events.append((name, value))
                super().__setattr__(name, value)
        port = Port()

        def opened():
            events.append('open')
            self.assertEqual(port.port, 'simulated')

        def reply(request):
            self.assertEqual(events, ['open', ('rts', False), ('dtr', False)])
            response = subprocess.check_output([sys.argv[1]], input=request.strip() + b'\n', timeout=5)
            stream = io.BytesIO(change(response.replace(b'\n', b'\nlog\xff\r\n')))
            port.read.side_effect = lambda size: stream.read(min(size, 37))
            return len(request)

        port.open.side_effect = opened
        port.write.side_effect = reply
        target = io.BytesIO()
        try:
            capture(port, 'simulated', target)
        finally:
            port.close.assert_called_once()
        target.seek(0)
        return Image.open(target)

    def test_snapshot(self):
        image = self.simulate(lambda data: b'partial log' + data)
        self.assertEqual((image.format, image.size, image.mode), ('PNG', (792, 272), '1'))
        self.assertEqual(image.getpixel((0, 0)), 0)
        self.assertEqual(image.getpixel((791, 271)), 0)
        self.assertEqual(image.histogram()[0], 2)

    def test_corrupt(self):
        with self.assertRaisesRegex(ValueError, 'checksum'):
            self.simulate(lambda data: data.replace(b' 00000 80', b' 00000 81'))
        with self.assertRaisesRegex(ValueError, 'offset'):
            self.simulate(lambda data: data.split(b'\n', 1)[1])

    def test_refusal_and_timeout(self):
        with self.assertRaisesRegex(ValueError, 'No shareable'):
            self.simulate(lambda data: data[:10] + b'unavailable\n')
        with patch('screenshot.time.monotonic', side_effect=[0, 1, 16]):
            with self.assertRaisesRegex(TimeoutError, 'setup'):
                self.simulate(lambda data: b'log only\n')


if __name__ == '__main__':
    unittest.main(argv=sys.argv[:1])
