// Shows the project README on the page while no bridge is connected. A small
// Markdown renderer for what README.md uses: headings, paragraphs, lists,
// tables, block quotes, fenced code, links, images, bold, italic, code, and
// raw HTML blocks (the banner). The README comes from the same site as the
// page (gh-pages carries a copy), so its raw HTML is trusted like the page's
// own; everything else is escaped.

export const REPO_URL = "https://github.com/trnubo/bt-hid-bridge";

const esc = (s) => s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
  .replace(/"/g, "&quot;");

// GitHub's heading anchors: lower case, punctuation dropped, spaces to dashes.
export const slug = (text) => text.toLowerCase().replace(/<[^>]*>/g, "")
  .replace(/[^\p{L}\p{N} _-]/gu, "").replace(/ /g, "-");

// Relative links go to the repository on GitHub (only the README and its
// images are published with the page); images load from beside the README.
function resolve(url, base, image) {
  if (/^[a-z]+:|^#/i.test(url)) return url;
  if (image) return new URL(url, base).href;
  const kind = url.split("#")[0].endsWith("/") ? "tree" : "blob";
  return `${REPO_URL}/${kind}/main/${url.replace(/^\.\//, "")}`;
}

export function inline(text, base) {
  const codes = [];
  let s = esc(text).replace(/`([^`]+)`/g, (_, c) => `\u0000${codes.push(c) - 1}\u0000`);
  s = s.replace(/!\[([^\]]*)\]\(([^)\s]+)\)/g, (_, alt, url) =>
    `<img src="${resolve(url, base, true)}" alt="${alt}">`);
  s = s.replace(/\[([^\]]+)\]\(([^)\s]+)\)/g, (_, label, url) =>
    `<a href="${resolve(url, base, false)}">${label}</a>`);
  s = s.replace(/&lt;(https?:\/\/[^\s&]+)&gt;/g, (_, url) => `<a href="${url}">${url}</a>`);
  s = s.replace(/\*\*([^*]+)\*\*/g, "<strong>$1</strong>");
  s = s.replace(/(^|[^*\w])\*([^*\s][^*]*)\*/g, "$1<em>$2</em>");
  return s.replace(/\u0000(\d+)\u0000/g, (_, i) => `<code>${codes[i]}</code>`);
}

function table(rows, base) {
  const cells = (r) => r.trim().replace(/^\||\|$/g, "").split("|").map((c) => c.trim());
  const head = cells(rows[0]).map((c) => `<th>${inline(c, base)}</th>`).join("");
  const body = rows.slice(2).map((r) =>
    `<tr>${cells(r).map((c) => `<td>${inline(c, base)}</td>`).join("")}</tr>`).join("");
  return `<div class="md-table"><table><thead><tr>${head}</tr></thead><tbody>${body}</tbody></table></div>`;
}

// One list (bulleted or numbered); continuation lines are indented.
function list(lines, base) {
  const ordered = /^\d+\. /.test(lines[0]);
  const items = [];
  for (const line of lines) {
    const m = line.match(/^(?:[-*]|\d+\.) (.*)$/);
    if (m) items.push(m[1]);
    else items[items.length - 1] += " " + line.trim();
  }
  const tag = ordered ? "ol" : "ul";
  return `<${tag}>${items.map((i) => `<li>${inline(i, base)}</li>`).join("")}</${tag}>`;
}

const isItem = (l) => /^(?:[-*]|\d+\.) /.test(l);
const startsBlock = (l) => /^(#{1,6} |```|> |\|)/.test(l) || isItem(l);

export function renderMarkdown(md, base) {
  const lines = md.replace(/\r\n/g, "\n").split("\n");
  const out = [];
  let i = 0;
  while (i < lines.length) {
    const line = lines[i];
    if (line.trim() === "") { i++; continue; }
    let m;
    if ((m = line.match(/^(#{1,6}) (.*)$/))) {
      const n = m[1].length;
      out.push(`<h${n} id="${slug(m[2])}">${inline(m[2], base)}</h${n}>`);
      i++;
    } else if (line.startsWith("```")) {
      const code = [];
      for (i++; i < lines.length && !lines[i].startsWith("```"); i++) code.push(lines[i]);
      i++;
      out.push(`<pre><code>${esc(code.join("\n"))}</code></pre>`);
    } else if (line.startsWith("|")) {
      const rows = [];
      for (; i < lines.length && lines[i].startsWith("|"); i++) rows.push(lines[i]);
      out.push(table(rows, base));
    } else if (line.startsWith(">")) {
      const quote = [];
      for (; i < lines.length && lines[i].startsWith(">"); i++) quote.push(lines[i].replace(/^> ?/, ""));
      out.push(`<blockquote>${renderMarkdown(quote.join("\n"), base)}</blockquote>`);
    } else if (isItem(line)) {
      const items = [];
      for (; i < lines.length && (isItem(lines[i]) || /^ {2,}\S/.test(lines[i])); i++) items.push(lines[i]);
      out.push(list(items, base));
    } else {
      const para = [];
      for (; i < lines.length && lines[i].trim() !== "" && (para.length === 0 || !startsBlock(lines[i])); i++) {
        para.push(lines[i]);
      }
      const text = para.join("\n");
      const raw = text.startsWith("<") && !/^<https?:/.test(text);
      out.push(raw ? text.replace(/\b(src|href)="([^"]+)"/g,
        (_, attr, url) => `${attr}="${resolve(url, base, attr === "src")}"`)
        : `<p>${inline(text, base)}</p>`);
    }
  }
  return out.join("\n");
}

// The README beside the page (gh-pages), or the repository's when the page
// is served from a checkout's root (http://localhost:8000/web/).
const CANDIDATES = ["README.md", "../README.md"];

export async function loadReadme(target, candidates = CANDIDATES) {
  for (const c of candidates) {
    const url = new URL(c, document.baseURI);
    try {
      const resp = await fetch(url, { cache: "no-cache" });
      if (!resp.ok) continue;
      target.innerHTML = renderMarkdown(await resp.text(), url);
      return true;
    } catch {
      // not there: try the next
    }
  }
  return false;
}
