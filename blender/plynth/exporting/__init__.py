import re


# Returns the text with every character other than a letter, digit or "_" replaced by "_".
def sanitize(text):
    return re.sub(r"[^A-Za-z0-9_]", "_", text or "")
