# Technical reference library (third-party, local only)

Made by `tools/refs/fetch_refs.sh` in the PSPRecomp-Research repository. The
subject index (which file answers which question) is that repository's
`docs/REFERENCES.md`; start there.

Everything under `sources/` belongs to its authors and keeps its own licence
(see each folder's LICENSE / COPYING, and the table in `docs/REFERENCES.md`).
It is here to be **read**, not copied into our code:

- PPSSPP (GPL-2.0+) and vfpu-docs (GPL-3.0): learn behaviour, never copy code.
- pspsdk (BSD) and uOFW (MIT): may be borrowed with credit in THIRD_PARTY.md.
- upspd and psp-re: no licence given; read only, quote nothing at length.

Do not commit or publish anything from this folder. `PROVENANCE.tsv` records
the exact commit of each source. Re-run the fetch script to update.
