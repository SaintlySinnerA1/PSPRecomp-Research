#!/usr/bin/env node
// Dead links in Markdown files: local files that are not there, and #headings that are not in them.
//
//   node tools/check_links.js                every .md file git knows
//   node tools/check_links.js README.md ...  these
//
// Web addresses are not opened. Exit code 1 when a link is dead.
'use strict';
const fs = require('fs'), path = require('path');
const files = process.argv.length > 2 ? process.argv.slice(2) : require('child_process').execFileSync('git', ['ls-files', '*.md'], { encoding: 'utf8' }).split('\n').filter(Boolean);
const anchor = (heading) => heading.toLowerCase().replace(/\[([^\]]*)\]\([^)]*\)/g, '$1').replace(/[`*]/g, '').replace(/[^\p{L}\p{N}\s_-]/gu, '').trim().replace(/\s/g, '-');
const prose = (t) => t.replace(/^(```|~~~)[\s\S]*?^\1/gm, '');
const known = new Map();
const anchorsOf = (file) => {
    if (!known.has(file)) {
        const t = prose(fs.readFileSync(file, 'utf8').replace(/\r/g, '')), seen = new Map(), all = new Set([...t.matchAll(/(?:id|name)="([^"]+)"/g)].map((m) => m[1]));
        for (const m of t.matchAll(/^#+ +(.*)$/gm)) { const a = anchor(m[1]), n = seen.get(a) || 0; seen.set(a, n + 1); all.add(n ? `${a}-${n}` : a); }
        known.set(file, all);
    }
    return known.get(file);
};
let dead = 0, links = 0;
for (const file of files) for (const m of prose(fs.readFileSync(file, 'utf8').replace(/\r/g, '')).replace(/`[^`\n]*`/g, '').matchAll(/\]\(<?([^)\s>]+)>?(?:\s+"[^"]*")?\)|(?:src|href)="([^"]+)"/g)) {
    const link = m[1] || m[2];
    if (/^[a-z][a-z+.-]*:/i.test(link)) continue;
    ++links;
    const [to, heading] = link.split('#').map(decodeURIComponent), target = to ? path.join(path.dirname(file), to) : file;
    if (!fs.existsSync(target)) { console.log(`${file}: no such file: ${link}`); ++dead; }
    else if (heading && /\.md$/.test(target) && !anchorsOf(target).has(heading)) { console.log(`${file}: no such heading: ${link}`); ++dead; }
}
console.log(`${files.length} files, ${links} local links, ${dead} dead`);
process.exitCode = dead ? 1 : 0;
