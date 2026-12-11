# Thesis — LaTeX source

LaTeX edition of *Branch Prediction for Embedded Processors: Storage Efficiency, State Loss, and Overlooked Factors* (Ben Herr).

## Build

```sh
latexmk -pdf thesis.tex
# or: pdflatex thesis && bibtex thesis && pdflatex thesis && pdflatex thesis
```

Requires a standard TeX Live / MiKTeX install (report class, xltabular, tcolorbox, enumitem, tocbibind, cite, xurl, hyperref). `IEEEtran.bst` is bundled.

## Layout

| Path | Contents |
|---|---|
| `thesis.tex` | Main file: preamble, title page, front matter, chapter order, bibliography |
| `frontmatter/abstract.tex` | Abstract |
| `chapters/ch1.tex` … `ch7.tex` | Chapters 1–7 |
| `chapters/appA.tex` … `appC.tex` | Appendices A–C |
| `refs.bib` | Bibliography database (27 entries) |
| `IEEEtran.bst` | IEEE bibliography style (unsorted: numbered in order of first citation) |
| `figures/` | Figures 4.1 and 4.2 |
| `tools/html2tex.py` | Converter used to generate the chapter files from the HTML/PDF edition |

## Fill in before submission

Title-page fields are placeholders, defined near the top of `thesis.tex`: `\university`, `\department`, `\degreename`, `\advisor`, `\thesisdate`.

If your university provides its own thesis class, keep `chapters/`, `frontmatter/`, `refs.bib` and `figures/`, and copy the helper macros (`\code`, `\evlabel`, `\tablenote`, the `L`/`R` column types and the `notebox` environment) from the preamble.

## References

IEEE style via `IEEEtran.bst`, with `\cite` rendered as `[1], [2]` and ranges as `[14]–[16]`. Only bibliographic details present in the study's source notes are included; missing fields are omitted rather than reconstructed.
