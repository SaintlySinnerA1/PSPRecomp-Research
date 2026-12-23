#!/usr/bin/env node
// Publish check: run before every push (and before anything becomes public).
//   node tools/publish_check.js            # files in the index (what a commit would hold)
//   node tools/publish_check.js --staged   # only the files the next commit adds or changes
//                                          # (the pre-commit hook: a moment instead of seconds)
//   node tools/publish_check.js --history  # every file in every commit of HEAD
//   node tools/publish_check.js --history <rev>  # ... of <rev>
//   node tools/publish_check.js --history <sha> --not --remotes
//        # only commits no remote has yet (the pre-push hook); every argument
//        # after --history goes to git rev-list / git log
// With --history it also checks every commit's author, committer and message:
// e-mail addresses must be GitHub no-reply ones, so a personal address can
// never be pushed in commit metadata.
// Exit code 1 when anything is found. See CONTRIBUTING.md "What never goes in".
//
// Personal strings (names, e-mail addresses, home paths) to search for are read
// from a file OUTSIDE the repo so the check itself does not publish them:
//   $PUBLISH_CHECK_PRIVATE, else C:/dev/recomp/publish_check.private.txt
//   (one string per line, case-insensitive; '#' comments).
"use strict";
const { execFileSync } = require("child_process");
const fs = require("fs");

const history = process.argv.includes("--history");
const staged = !history && process.argv.includes("--staged");
const historyArgs = history ? process.argv.slice(process.argv.indexOf("--history") + 1) : [];
if (history && !historyArgs.length) historyArgs.push("HEAD");
const git = (...args) => execFileSync("git", args, { maxBuffer: 1 << 30 });

// Many objects from one git process: starting git once per file or per commit
// took minutes over the whole history. Calls each(id, bytes) for every id.
function readObjects(ids, each) {
    const kAtOnce = 200;
    for (let i = 0; i < ids.length; i += kAtOnce) {
        const part = ids.slice(i, i + kAtOnce);
        const out = execFileSync("git", ["cat-file", "--batch"], { input: part.join("\n") + "\n", maxBuffer: 1 << 30 });
        let at = 0;
        for (const id of part) {
            const eol = out.indexOf(10, at);
            const head = out.subarray(at, eol).toString().split(" ");   // <id> <type> <size>
            if (eol < 0 || head[0] !== id || head.length !== 3) throw new Error(`git cat-file: no object ${id}`);
            const size = Number(head[2]);
            each(id, out.subarray(eol + 1, eol + 1 + size));
            at = eol + 1 + size + 1;
        }
    }
}

// Paths that are game data, recompiled code, dumps, credentials.
const forbiddenPath = [
    [/\.(iso|cso|pbp|prx|elf|pmf|at3|ppm|ram)$/i, "game data or dump"],
    [/(^|\/)(BOOT|EBOOT|DATA)\.BIN$/i, "game executable or archive"],
    [/(^|\/)(PSP_GAME|PSP_DATA|SAVEDATA)\//i, "disc or save folder"],
    [/(^|\/)generated\/|generated_unit_\d+\.cpp$|overlay_table\.inc$/, "recompiled game code"],
    [/(^|\/)(shots_[^/]*|golden|runs|captures|ram_dump[^/]*|frame_dump[^/]*)\//, "test output / captures"],
    [/\/re\/out\//, "RE database built from game bytes"],
    [/\.(erf|gff|mmh|msh|mdb|dds)$/i, "third-party game asset"],
    [/^(?!docs\/evidence\/video\/[^/]+\.mp4$).*\.(mp4|mov|webm|mkv|avi)$/i, "video outside docs/evidence/video/"],
    [/(^|\/)(\.env(\..*)?|credentials[^/]*\.json|secrets[^/]*\.json|settings\.local\.json|local\.games\.psd1)$/, "credentials or machine-local settings"],
    [/\.(pem|key|pfx)$/i, "private key"],
];
// Large binaries need to be on this list (licence recorded in THIRD_PARTY.md).
const allowedBinary = [
    /^profiles\/vcs\/third_party\/ffmpeg\//, /^third_party\//,
    /\.spv$/,                                              // compiled shaders; the sources sit beside them
    /^profiles\/vcs\/data\/VCSProject2DFX_Lights\.bin$/,   // from Project2DFX (MIT): tools/import_project2dfx_lights.py
    /^docs\/evidence\/video\/[^/]+\.(mp4|webp)$/,          // our own short clips of the mods, limits below
];
const kMaxBytes = 2 * 1024 * 1024;

const secretContent = [
    [/-----BEGIN (RSA |EC |OPENSSH |)PRIVATE KEY-----/, "private key"],
    [/\bgh[pousr]_[A-Za-z0-9]{36,}\b/, "GitHub token"],
    [/\bsk-(ant-)?[A-Za-z0-9_-]{20,}\b/, "API key"],
    [/\bAKIA[0-9A-Z]{16}\b/, "AWS key"],
    [/\bxox[abp]-[A-Za-z0-9-]{10,}\b/, "Slack token"],
];

let personal = [];
const privateFile = process.env.PUBLISH_CHECK_PRIVATE || "C:/dev/recomp/publish_check.private.txt";
if (fs.existsSync(privateFile)) {
    personal = fs.readFileSync(privateFile, "utf8").split(/\r?\n/).map((s) => s.trim())
        .filter((s) => s && !s.startsWith("#")).map((s) => s.toLowerCase());
} else {
    console.warn(`note: ${privateFile} not found; personal-string search skipped`);
}

// [path, blob id] pairs to check.
let entries = [];
if (history) {
    const seen = new Set();
    for (const commit of git("rev-list", ...historyArgs).toString().split("\n").filter(Boolean)) {
        for (const line of git("ls-tree", "-r", commit).toString().split("\n").filter(Boolean)) {
            const [meta, path] = line.split("\t");
            const blob = meta.split(" ")[2];
            const key = path + "\0" + blob;
            if (!seen.has(key)) { seen.add(key); entries.push([path, blob, commit.slice(0, 8)]); }
        }
    }
} else {
    // --staged: only what the next commit adds, copies, changes or renames.
    const only = staged
        ? new Set(git("diff", "--cached", "--name-only", "--diff-filter=ACMR").toString().split("\n").filter(Boolean))
        : null;
    for (const line of git("ls-files", "-s").toString().split("\n").filter(Boolean)) {
        const [meta, path] = line.split("\t");
        if (only && !only.has(path)) continue;
        entries.push([path, meta.split(" ")[1], "index"]);
    }
}

const problems = [];

// E-mail addresses allowed in commit metadata: GitHub no-reply ones only
// (and the co-author line of the AI tool that helped).
const publicEmail = (e) => /@users\.noreply\.github\.com$/i.test(e) || /^noreply@(github|anthropic)\.com$/i.test(e);
if (history) {
    const sep = "\u0001", end = "\u0002";
    const log = git("log", "--format=%H" + sep + "%an" + sep + "%ae" + sep + "%cn" + sep + "%ce" + sep + "%B" + end, ...historyArgs).toString();
    for (const rec of log.split(end)) {
        const f = rec.replace(/^\s+/, "").split(sep);
        if (f.length < 6) continue;
        const [hash, an, ae, cn, ce, body] = f;
        const where = hash.slice(0, 8);
        if (!publicEmail(ae)) problems.push(`${where} commit author e-mail is not a GitHub no-reply address`);
        if (!publicEmail(ce)) problems.push(`${where} commit committer e-mail is not a GitHub no-reply address`);
        for (const m of body.matchAll(/[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}/g))
            if (!publicEmail(m[0])) problems.push(`${where} commit message holds an e-mail address that is not a no-reply one`);
        const meta = [an, ae, cn, ce, body].join("\n").toLowerCase();
        for (const p of personal) if (meta.includes(p)) problems.push(`${where} commit metadata holds a personal string (see private list)`);
    }
} else if (personal.length) {
    // Before committing: the identity the next commit will carry.
    let email = "";
    try { email = git("config", "user.email").toString().trim(); } catch (_) {}
    if (email && !publicEmail(email))
        problems.push("git user.email is not a GitHub no-reply address: new commits would carry it (git config user.email <id>+<user>@users.noreply.github.com)");
}

// What is wrong with a file's contents. Only the size and the kind of file
// depend on where it is, so they are judged per path below.
const blobsDone = new Map();
readObjects([...new Set(entries.map((e) => e[1]))], (blob, data) => {
    const binary = data.subarray(0, 8000).includes(0);
    const found = [];
    if (!binary) {
        const text = data.toString("utf8");
        for (const [re, why] of secretContent) if (re.test(text)) found.push(why);
        const lower = text.toLowerCase();
        for (const p of personal) if (lower.includes(p)) found.push("personal string (see private list)");
    }
    blobsDone.set(blob, { size: data.length, binary, found });
});
for (const [path, blob, where] of entries) {
    for (const [re, why] of forbiddenPath) if (re.test(path)) problems.push(`${where} ${path}: ${why}`);
    const { size: bytes, binary, found } = blobsDone.get(blob);
    const result = [...found];
    if (bytes > kMaxBytes && !allowedBinary.some((re) => re.test(path)))
        result.push(`large file (${(bytes / 1048576).toFixed(1)} MB)`);
    if (binary && !allowedBinary.some((re) => re.test(path)) && !/\.(png|jpg|ico|ttf|otf)$/i.test(path))
        result.push("binary file not on the allow list");
    for (const r of result) problems.push(`${where} ${path}: ${r}`);
    // Game screenshots are allowed only as evidence: in docs/evidence/, small
    // (PSP resolution), and each one listed in docs/evidence/README.md.
    if (/^docs\/evidence\/.+\.(png|jpg)$/i.test(path) && where === "index") {
        const size = git("cat-file", "-s", blob).toString().trim() | 0;
        if (size > 300 * 1024) problems.push(`${where} ${path}: evidence image over 300 KB (shrink with tools/test/shrink_png.js)`);
        const listed = git("ls-files", "docs/evidence/README.md").toString().trim() !== "" &&
            git("show", ":docs/evidence/README.md").toString().includes(path.slice("docs/evidence/".length));
        if (!listed) problems.push(`${where} ${path}: evidence image not listed in docs/evidence/README.md`);
    }
    // Short silent clips of our own mods (the owner, 2026-12-22), and the
    // moving previews that pages can show: few, small and listed.
    if (/^docs\/evidence\/video\//.test(path) && where === "index") {
        const size = Number(git("cat-file", "-s", blob).toString().trim());
        const limit = /\.mp4$/i.test(path) ? 9 : /\.webp$/i.test(path) ? 4 : 0;   // MB
        if (size > limit * 1024 * 1024) problems.push(`${where} ${path}: over ${limit} MB, or not an .mp4 or .webp`);
        if (/\.mp4$/i.test(path) && git("cat-file", "blob", blob).includes("mp4a")) problems.push(`${where} ${path}: has a sound track (clips are silent)`);
        if (!git("show", ":docs/evidence/README.md").toString().includes(path.slice("docs/evidence/".length))) problems.push(`${where} ${path}: clip not listed in docs/evidence/README.md`);
        if (git("ls-files", "docs/evidence/video").toString().split("\n").filter((p) => /\.mp4$/i.test(p)).length > 4) problems.push(`${where} ${path}: more than 4 clips`);
    }
}

if (problems.length) {
    console.log(`${problems.length} problem(s):`);
    for (const p of problems.slice(0, 200)) console.log("  " + p);
    if (problems.length > 200) console.log(`  ... ${problems.length - 200} more`);
    process.exit(1);
}
console.log(`publish check: ${entries.length} file versions clean`);
