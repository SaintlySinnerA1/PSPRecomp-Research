// html2text.js <in.html> <out.txt>: strip an HTML page to searchable text
// (one block per line). Used for reference manuals published only as HTML.
const fs = require("fs");
const [, , input, output] = process.argv;
let s = fs.readFileSync(input, "utf8");
s = s.replace(/<(script|style)[\s\S]*?<\/\1>/gi, "")
     .replace(/<(br|\/p|\/div|\/h[1-6]|\/li|\/tr|\/pre|\/table)[^>]*>/gi, "\n")
     .replace(/<\/t[dh]>/gi, "\t")
     .replace(/<h([1-6])[^>]*>/gi, (m, n) => "\n" + "#".repeat(+n) + " ")
     .replace(/<[^>]+>/g, "")
     .replace(/&lt;/g, "<").replace(/&gt;/g, ">").replace(/&quot;/g, '"')
     .replace(/&#39;/g, "'").replace(/&nbsp;/g, " ").replace(/&amp;/g, "&")
     .replace(/[ \t]+\n/g, "\n").replace(/\n{3,}/g, "\n\n");
fs.writeFileSync(output, s.trim() + "\n");
console.log(`${output}: ${s.split("\n").length} lines`);
