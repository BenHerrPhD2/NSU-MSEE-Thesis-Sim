#!/usr/bin/env python3
"""Convert the thesis HTML (Embedded_Branch_Prediction_Thesis.html) into LaTeX chapter files.

Output: chapters/*.tex (one per chapter/appendix) and frontmatter/abstract.tex.
Numbers and text are carried over verbatim; only markup is translated.
"""
import re, sys, pathlib
from bs4 import BeautifulSoup, NavigableString, Tag

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else ROOT.parent / "Embedded_Branch_Prediction_Thesis.html")

CITE_KEYS = [
    "seznec2011tage", "seznecbpresearch", "embench", "coremark", "ibexintegration",
    "ibexpipeline", "cv32e40p", "cortexm4ds", "fe310", "cortexm7prefetch",
    "cortexm7actlr", "veereh1", "swerveh1prm", "cva6params", "cva6configpkg",
    "cva6bht", "vuciniarski2003ctxsw", "csaf2018", "opts2002", "schoeberlpatmos",
    "burguiere2011wcet", "lichronos", "patmos2005gating", "hicks2010bias",
    "cortexm3btf", "norcas2026subkb", "riscvunpriv",
]

UNI = {
    "\u2212": "\\textminus{}", "\u00d7": "\\texttimes{}", "\u2265": "$\\geq$", "\u2264": "$\\leq$",
    "\u2192": "$\\rightarrow$", "\u00b1": "\\textpm{}", "\u2080": "\\textsubscript{0}",
    "\u00e8": "\\`e", "\u00a0": "~", "\u2013": "--", "\u2014": "---",
    "\u201c": "``", "\u201d": "''", "\u2018": "`", "\u2019": "'", "\u2026": "\\ldots{}",
}
SPECIAL = {"\\": "\\textbackslash{}", "&": "\\&", "%": "\\%", "$": "\\$", "#": "\\#",
           "_": "\\_", "{": "\\{", "}": "\\}", "~": "\\textasciitilde{}", "^": "\\textasciicircum{}"}

labels = {}   # ("T","4.1") -> "t4-1"


def esc(s):
    out = []
    for ch in s:
        if ch in SPECIAL:
            out.append(SPECIAL[ch])
        elif ch in UNI:
            out.append(UNI[ch])
        elif ord(ch) > 127:
            raise ValueError(f"unmapped char {ch!r} U+{ord(ch):04X}")
        else:
            out.append(ch)
    return "".join(out)


def esc_code(s):
    e = esc(s)
    # allow line breaks in long identifiers/paths
    return re.sub(r"(/|\\_|=|,|\.)", r"\1\\allowbreak{}", e)


def fix_quotes(s):
    # straight double quotes -> TeX quotes
    s = re.sub(r'(^|[\s(\[{~-])"', r"\1``", s)
    return s.replace('"', "''")


XREF_RE = re.compile(
    r"\b(Tables?|Figures?|Sections?|Chapters?|Appendix|Appendices)"
    r"((?:(?:\s+|,\s*|\s+and\s+|\s*--\s*)[A-C1-9](?:\.\d+)*)+)")
KIND = {"Tab": "T", "Fig": "F", "Sec": "S", "Cha": "C", "App": "C"}


def xrefs(s):
    def rep(m):
        kind = KIND[m.group(1)[:3]]
        def tok(t):
            key = labels.get((kind, t.group(0)))
            return f"\\ref{{{key}}}" if key else t.group(0)
        body = re.sub(r"[A-C1-9](?:\.\d+)*", tok, m.group(2))
        body = re.sub(r"^\s+(?=\\ref)", "~", body)
        return m.group(1) + body
    return XREF_RE.sub(rep, s)


def cites(s):
    def rep(m):
        n = int(m.group(1))
        return f"\\cite{{{CITE_KEYS[n - 1]}}}"
    # collapse "[1], [2]" lists into one \cite so IEEEtran/cite prints them consistently
    s = re.sub(r"\[(\d{1,2})\]((?:,\s*\[\d{1,2}\])+)",
               lambda m: "\\cite{" + ",".join(CITE_KEYS[int(x) - 1] for x in re.findall(r"\d+", m.group(0))) + "}", s)
    return re.sub(r"\[(\d{1,2})\]", rep, s)


def text(node):
    s = fix_quotes(esc(str(node)))
    s = cites(s)
    return xrefs(s)


def inline(el):
    out = []
    for c in el.children:
        if isinstance(c, NavigableString):
            if c.__class__.__name__ == "Comment":
                continue
            out.append(text(c))
        elif isinstance(c, Tag):
            out.append(tag(c))
    return "".join(out)


def tag(t):
    n = t.name
    if n == "b" or n == "strong":
        return f"\\textbf{{{inline(t)}}}"
    if n == "i" or n == "em":
        return f"\\emph{{{inline(t)}}}"
    if n == "code":
        return f"\\code{{{esc_code(t.get_text())}}}"
    if n == "br":
        return "\\\\\n"
    if n == "span":
        if "label" in t.get("class", []):
            return f"\\evlabel{{{esc(t.get_text().strip('[]'))}}}"
        return inline(t)
    if n == "a":
        return inline(t)
    if n == "sup":
        return f"\\textsuperscript{{{inline(t)}}}"
    if n == "sub":
        return f"\\textsubscript{{{inline(t)}}}"
    return block(t)


def lst(t):
    env = "enumerate" if t.name == "ol" else "itemize"
    opt = f"[start={t['start']}]" if t.get("start") else ""
    items = []
    for li in t.find_all("li", recursive=False):
        items.append("  \\item " + blocks(li).strip())
    return f"\\begin{{{env}}}{opt}\n" + "\n".join(items) + f"\n\\end{{{env}}}\n"


def plain_len(cell):
    return len(cell.get_text(" ", strip=True))


def table(t):
    tid = t.get("id")
    cap = t.find("caption")
    rows = t.find_all("tr")
    head = t.find("thead").find_all("tr") if t.find("thead") else []
    body = [r for r in rows if r not in head]
    ncol = max(len(r.find_all(["td", "th"])) for r in rows)
    spec, est = [], []
    for j in range(ncol):
        cells = [r.find_all(["td", "th"])[j] for r in rows if len(r.find_all(["td", "th"])) > j]
        bcells = [c for c in cells if c.name == "td"] or cells
        num = all("n" in c.get("class", []) for c in bcells)
        longest = max(plain_len(c) for c in cells)
        est.append(min(longest, 60) + 2)
        if num:
            spec.append("r")
        elif longest > 28:
            spec.append("L")
        else:
            spec.append("l")
    # ~78 characters of \small text fit the 6in text block; beyond that, let every column wrap
    if sum(est) > 78:
        xcols = [j for j in range(ncol)]
        w = [est[j] ** 0.75 for j in xcols]
        scale = len(xcols) / sum(w)
        spec = [f">{{\\hsize={w[j] * scale:.3f}\\hsize{'' if spec[j] != 'r' else ''}}}{'R' if spec[j] == 'r' else 'L'}"
                for j in range(ncol)]
        use_x = True
    else:
        use_x = "L" in spec
    colspec = "".join(spec)
    size = "\\small" if ncol >= 5 or use_x else ""
    if ncol >= 6 and sum(est) > 78:
        size = "\\footnotesize"

    def row(r):
        return " & ".join(inline(c).strip() for c in r.find_all(["td", "th"])) + " \\\\"

    caption = inline(cap).strip() if cap else ""
    note = ""
    nxt = t.find_next_sibling()
    lines = []
    env = "xltabular" if use_x else "longtable"
    width = "{\\linewidth}" if use_x else ""
    lines.append("\\begingroup" + size + "\\setlength{\\tabcolsep}{4pt}\\renewcommand{\\arraystretch}{1.15}")
    lines.append(f"\\begin{{{env}}}{width}{{@{{}}{colspec}@{{}}}}")
    lines.append(f"\\caption{{{caption}}}\\label{{{tid}}}\\\\")
    lines.append("\\toprule")
    for r in head:
        lines.append(" & ".join(f"\\textbf{{{inline(c).strip()}}}" for c in r.find_all(["th", "td"])) + " \\\\")
    lines.append("\\midrule\n\\endfirsthead")
    lines.append(f"\\multicolumn{{{ncol}}}{{@{{}}l}}{{\\footnotesize\\itshape Table \\thetable\\ (continued)}}\\\\\n\\toprule")
    for r in head:
        lines.append(" & ".join(f"\\textbf{{{inline(c).strip()}}}" for c in r.find_all(["th", "td"])) + " \\\\")
    lines.append("\\midrule\n\\endhead")
    lines.append("\\bottomrule\n\\endlastfoot")
    for r in body:
        lines.append(row(r))
    lines.append(f"\\end{{{env}}}\n\\endgroup\n")
    return "\n".join(lines)


def figure(f):
    img = f.find("img")
    cap = f.find("figcaption")
    fid = f.get("id")
    name = {"f4-1": "embedded_mpki_vs_budget", "f4-2": "embedded_per_bench_1kb"}[fid]
    return ("\\begin{figure}[htbp]\n\\centering\n"
            f"\\includegraphics[width=\\linewidth]{{figures/{name}.png}}\n"
            f"\\caption{{{inline(cap).strip()}}}\\label{{{fid}}}\n\\end{{figure}}\n")


def heading_title(h):
    h2 = BeautifulSoup(str(h), "html.parser").find(h.name)
    labs = [s.extract() for s in h2.find_all("span", class_="label")]
    raw = h2.get_text()
    raw = re.sub(r"^[A-C1-9](?:\.\d+)*\u00a0\u00a0", "", raw).strip()
    short = fix_quotes(esc(raw))
    full = short + "".join(" " + f"\\evlabel{{{esc(l.get_text().strip('[]'))}}}" for l in labs)
    return short, full


def block(t):
    n = t.name
    cls = t.get("class", [])
    if n == "p":
        body = inline(t).strip()
        if "tnote" in cls:
            return f"\\tablenote{{{body}}}\n"
        if "keywords" in cls:
            return f"\\par\\medskip\\noindent {body}\n"
        return body + "\n"
    if n in ("ul", "ol"):
        return lst(t)
    if n == "table":
        return table(t)
    if n == "figure":
        return figure(t)
    if n == "pre":
        return "\\begin{verbatim}\n" + t.get_text().strip("\n") + "\n\\end{verbatim}\n"
    if n == "div" and "note" in cls:
        return "\\begin{notebox}\n" + blocks(t) + "\\end{notebox}\n"
    if n == "div":
        return blocks(t)
    if n == "h2":
        short, full = heading_title(t)
        sid = t.get("id")
        opt = f"[{short}]" if short != full else ""
        return f"\n\\section{opt}{{{full}}}\\label{{{sid}}}\n"
    if n == "h3":
        short, full = heading_title(t)
        return f"\n\\subsection*{{{full}}}\n"
    if n == "script":
        return ""
    raise ValueError(f"unhandled tag {n} {cls}")


def blocks(el):
    out = []
    for c in el.children:
        if isinstance(c, NavigableString):
            if c.strip() and c.__class__.__name__ != "Comment":
                out.append(text(c).strip() + "\n")
        elif isinstance(c, Tag):
            out.append(block(c) if c.name not in ("b", "i", "code", "span", "a") else tag(c))
    return "\n".join(o for o in out if o)


def main():
    html = SRC.read_text()
    # Fact update: the follow-up work was committed after the PDF was produced (commit 2ffaab8).
    old = re.search(r"<h3>Uncommitted changes</h3>\s*<p>The following are in the prototype repository but not yet committed:</p>", html)
    if old:
        html = html.replace(old.group(0),
            "<h3>Version control</h3>\n<p>The follow-up work is committed in the prototype repository as commit "
            "<code>2ffaab8</code> (on top of the embedded-revamp commit <code>1f49ec9</code>). It contains:</p>")
    soup = BeautifulSoup(html, "html.parser")
    body = soup.body

    # label registry from the HTML's own numbering
    for h in body.find_all("h1", class_="chapter"):
        lab = h.get("data-label", "")
        m = re.match(r"(Chapter|Appendix) (\w+)", lab)
        if m:
            labels[("C", m.group(2))] = h["id"]
    for h in body.find_all("h2"):
        m = re.match(r"([A-C1-9](?:\.\d+)+)\u00a0", h.get_text())
        if m and h.get("id"):
            labels[("S", m.group(1))] = h["id"]
    for c in body.find_all("caption"):
        labels[("T", c["data-label"].split()[1])] = c.parent["id"]
    for c in body.find_all("figcaption"):
        labels[("F", c["data-label"].split()[1])] = c.parent["id"]

    outdir = ROOT / "chapters"
    outdir.mkdir(exist_ok=True)
    (ROOT / "frontmatter").mkdir(exist_ok=True)

    abstract = body.find("div", class_="abstract")
    (ROOT / "frontmatter" / "abstract.tex").write_text(blocks(abstract))

    chapters = body.find_all("h1", class_="chapter")
    manifest = []
    for h in chapters:
        cid = h["id"]
        if cid == "refs":  # bibliography is generated by BibTeX from refs.bib
            continue
        parts = []
        for sib in h.next_siblings:
            if isinstance(sib, Tag) and sib.name == "h1":
                break
            if isinstance(sib, Tag):
                parts.append(block(sib))
            elif isinstance(sib, NavigableString) and sib.strip() and sib.__class__.__name__ != "Comment":
                parts.append(text(sib))
        title = fix_quotes(esc(h.get_text().strip()))
        tex = f"\\chapter{{{title}}}\\label{{{cid}}}\n\n" + "\n".join(parts)
        tex = re.sub(r"\n{3,}", "\n\n", tex)
        (outdir / f"{cid}.tex").write_text(tex)
        manifest.append(cid)
    print("wrote", manifest)
    print("labels", len(labels))


if __name__ == "__main__":
    main()
