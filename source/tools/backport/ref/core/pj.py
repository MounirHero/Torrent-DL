import re
_PJ_KEYS = ("sdkVersion", "requiredSystemSoftwareVersion")


def patch_param_json(text: str, target: int, minor: int = 0) -> tuple[str, list[tuple[str, str, str]]]:
    """Lower version fields to the target, editing the text in place (keeps formatting)."""
    want = int(f"{target:02d}", 16) << 56 | (minor & 0xFF) << 48   # 4.03 -> 0x0403000000000000
    changes: list[tuple[str, str, str]] = []
    pat = re.compile(r'"(' + "|".join(_PJ_KEYS) + r')"(\s*:\s*)"(0x[0-9a-fA-F]+)"')

    def sub(m: re.Match) -> str:
        key, sep, val = m.groups()
        if int(val, 16) >> 56 <= want >> 56:          # same or lower major: leave it alone
            return m.group(0)
        new = f"0x{want:016x}"
        changes.append((key, val, new))
        return f'"{key}"{sep}"{new}"'

    return pat.sub(sub, text), changes


