"""Generate the Windows icon using only the reference project's existing Qt tools."""
from pathlib import Path
import struct
from PySide6.QtCore import QByteArray, QBuffer, QIODevice, Qt
from PySide6.QtGui import QImage, QPainter
from PySide6.QtSvg import QSvgRenderer

root = Path(__file__).resolve().parents[1]
output = root/'artifacts'/'icon'
output.mkdir(parents=True, exist_ok=True)
renderer = QSvgRenderer(str(root/'assets'/'splicelet.svg'))
if not renderer.isValid():
    raise RuntimeError('Invalid application icon.')
sizes = (16, 20, 24, 32, 40, 48, 64, 128, 256)
frames = []
for size in sizes:
    image = QImage(size, size, QImage.Format.Format_ARGB32_Premultiplied)
    image.fill(Qt.GlobalColor.transparent)
    painter = QPainter(image)
    painter.setRenderHint(QPainter.RenderHint.Antialiasing)
    renderer.render(painter)
    painter.end()
    data = QByteArray()
    buffer = QBuffer(data)
    buffer.open(QIODevice.OpenModeFlag.WriteOnly)
    if not image.save(buffer, 'PNG'):
        raise RuntimeError('Cannot render application icon.')
    frames.append(bytes(data))
offset = 6 + 16*len(frames)
directory = bytearray(struct.pack('<HHH', 0, 1, len(frames)))
for size, frame in zip(sizes, frames):
    directory.extend(struct.pack('<BBBBHHII', size % 256, size % 256, 0, 0, 1, 32, len(frame), offset))
    offset += len(frame)
(output/'splicelet.ico').write_bytes(directory + b''.join(frames))
