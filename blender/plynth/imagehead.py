PNG_SIGNATURE = bytes([0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A])
JPEG_SIGNATURE = bytes([0xFF, 0xD8])


# Returns the (width, height) written in the header of a PNG or JPEG file, or None when it cannot be read.
# Only the header is read, so the picture is not decoded.
def header_size(path):
    try:
        with open(path, "rb") as handle:
            head = handle.read(24)
            if head[:8] == PNG_SIGNATURE and head[12:16] == b"IHDR":
                return int.from_bytes(head[16:20], "big"), int.from_bytes(head[20:24], "big")
            if head[:2] != JPEG_SIGNATURE:
                return None
            handle.seek(2)
            while True:
                marker = handle.read(2)
                if len(marker) < 2 or marker[0] != 0xFF:
                    return None
                if marker[1] in (0xD8, 0x01) or 0xD0 <= marker[1] <= 0xD7:
                    continue
                length = handle.read(2)
                if len(length) < 2:
                    return None
                if marker[1] in (0xC0, 0xC1, 0xC2, 0xC3, 0xC5, 0xC6, 0xC7, 0xC9, 0xCA, 0xCB, 0xCD, 0xCE, 0xCF):
                    frame = handle.read(5)
                    return int.from_bytes(frame[3:5], "big"), int.from_bytes(frame[1:3], "big")
                handle.seek(int.from_bytes(length, "big") - 2, 1)
    except OSError:
        return None
