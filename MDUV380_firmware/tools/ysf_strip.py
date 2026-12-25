"""ysf_strip.py -- вихідний код C без гілок збірки з YSF (2026-12-25).

Частина структурних тестів (R43, R98-FIX1, R149) перевіряє швидке меню й список «0 Інші» типової збірки текстом, без препроцесора.
Збірка з YSF (ENABLE_YSF=1) свідомо змінює їх: плитка «Режим», «Скан тонів» у «0 Інші» (його рішення). without_ysf() залишає
текст таким, яким його бачить компілятор без YSF: гілки #if/#ifdef, умова яких згадує лише макроси YSF, викидаються (#else -- лишається);
решта препроцесора не чіпається.
"""
import re

YSF_MACROS = ("YSF_ENABLED", "YSF_VW_ENABLED", "CH_QUICKMENU_TONE_SCAN_ENABLED", "QG_MODE_TILE", "WIRESX_ENABLED")
_IF = re.compile(r"^\s*#\s*(if|ifdef|ifndef)\b(.*)$")
_ELSE = re.compile(r"^\s*#\s*(else|elif)\b")
_ENDIF = re.compile(r"^\s*#\s*endif\b")


def _ysf_cond(kind, cond):
    """True -- умова лише про YSF: без YSF вона хибна (для #if/#ifdef) або істинна (для #ifndef / #if !defined)."""
    names = re.findall(r"[A-Za-z_][A-Za-z0-9_]*", cond)
    names = [n for n in names if n not in ("defined",)]
    if names and any(n in YSF_MACROS for n in names) and ("||" not in cond) and ("!" not in cond) and (kind == "if"):
        return False   # «#if defined(YSF_ENABLED) && defined(ІНШЕ)» -- без YSF хибно, хоч би що там іще
    if not names or not all(n in YSF_MACROS for n in names):
        return None
    if kind == "ifndef":
        return True
    c = cond.strip()
    neg = c.startswith("!")
    return neg   # «#if defined(X)» / «#if defined(X) && defined(Y)» -> хибно; «#if !defined(X)» -> істинно


def without_ysf(src):
    out = []
    stack = []   # (керуємо?, поточна гілка видима?)
    for line in src.splitlines(True):
        m = _IF.match(line)
        if m:
            kind = m.group(1)
            if kind in ("ifdef", "ifndef"):
                cond = m.group(2)
            else:
                cond = m.group(2)
            v = _ysf_cond(kind, cond) if (kind != "if" or "defined" in cond) else None
            visible_parent = all(s[1] for s in stack if s[0]) if stack else True
            if v is None:
                stack.append((False, True))
                if visible_parent:
                    out.append(line)
            else:
                stack.append((True, v))
            continue
        if _ELSE.match(line) and stack:
            ctl, vis = stack[-1]
            if ctl:
                stack[-1] = (True, not vis)
                continue
            if all(s[1] for s in stack[:-1] if s[0]):
                out.append(line)
            continue
        if _ENDIF.match(line) and stack:
            ctl, _ = stack.pop()
            if not ctl and all(s[1] for s in stack if s[0]):
                out.append(line)
            continue
        if all(s[1] for s in stack if s[0]):
            out.append(line)
    return "".join(out)
