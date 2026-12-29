"""Render the existing qrcode matrix as grayscale PNG without a raster library."""
import struct
import zlib

import qrcode


def _chunk(tag: bytes, data: bytes) -> bytes:
    return (struct.pack(">I", len(data)) + tag + data
            + struct.pack(">I", zlib.crc32(tag + data)))


def encode_png(text: str) -> bytes:
    qr = qrcode.QRCode()
    qr.add_data(text)
    qr.make(fit=True)
    matrix = qr.get_matrix()  # Includes the quiet zone.
    side = len(matrix) * qr.box_size
    header = struct.pack(">IIBBBBB", side, side, 8, 0, 0, 0, 0)
    compressor = zlib.compressobj()
    pixels = (b"\xff" * qr.box_size, b"\x00" * qr.box_size)
    blocks = bytearray()
    for row in matrix:
        scanline = b"\x00" + b"".join(pixels[dark] for dark in row)
        blocks.extend(compressor.compress(scanline * qr.box_size))
    blocks.extend(compressor.flush())
    return (b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", header)
            + _chunk(b"IDAT", bytes(blocks)) + _chunk(b"IEND", b""))
