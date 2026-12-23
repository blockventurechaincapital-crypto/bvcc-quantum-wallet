import { randomBytes } from "node:crypto";
import { readFile } from "node:fs/promises";
import { createServer } from "node:http";

const HOST = "127.0.0.1";
const PORT = 4175;
const ROOT = new URL("./", import.meta.url);

const assets = new Map([
  ["/", ["public/index.html", "text/html; charset=utf-8"]],
  ["/styles.css", ["public/styles.css", "text/css; charset=utf-8"]],
  ["/bvcc-mark.png", ["public/bvcc-mark.png", "image/png"]],
  ["/app.js", ["public/app.js", "text/javascript; charset=utf-8"]],
  ["/protocol.js", ["public/protocol.js", "text/javascript; charset=utf-8"]],
  ["/serial.js", ["public/serial.js", "text/javascript; charset=utf-8"]],
  ["/verify.js", ["public/verify.js", "text/javascript; charset=utf-8"]],
  ["/eth.js", ["public/eth.js", "text/javascript; charset=utf-8"]],
  ["/router.js", ["public/router.js", "text/javascript; charset=utf-8"]],
  ["/tokens.js", ["public/tokens.js", "text/javascript; charset=utf-8"]],
  ["/onchain.js", ["public/onchain.js", "text/javascript; charset=utf-8"]],
]);

const server = createServer(async (request, response) => {
  response.setHeader("Cache-Control", "no-store");
  response.setHeader("X-Content-Type-Options", "nosniff");
  response.setHeader("Cross-Origin-Resource-Policy", "same-origin");
  response.setHeader("Referrer-Policy", "no-referrer");
  response.setHeader("Permissions-Policy", "serial=(self)");

  if (request.headers.host !== HOST + ":" + PORT) {
    response.writeHead(403).end();
    return;
  }
  if (request.method !== "GET" && request.method !== "HEAD") {
    response.writeHead(405, { Allow: "GET, HEAD" }).end();
    return;
  }

  const vendor = /^\/vendor\/(post-quantum|curves|hashes|ciphers)\/((?:[a-z0-9_-]+\/)?[a-z0-9_.-]+\.js)$/.exec(request.url);
  const asset = assets.get(request.url)
    ?? (vendor && ["node_modules/@noble/" + vendor[1] + "/" + vendor[2], "text/javascript; charset=utf-8"]);
  if (!asset) {
    response.writeHead(404).end();
    return;
  }

  try {
    let body = await readFile(new URL(asset[0], ROOT));
    if (request.url === "/") {
      const nonce = randomBytes(18).toString("base64");
      response.setHeader("Content-Security-Policy", [
        "default-src 'none'", "script-src 'self' 'nonce-" + nonce + "'", "style-src 'self'",
        "img-src 'self'", "connect-src 'none'", "base-uri 'none'", "frame-ancestors 'none'",
        "form-action 'none'",
      ].join("; "));
      body = Buffer.from(body.toString("utf8").replace("__IMPORT_MAP_NONCE__", nonce));
    }
    response.writeHead(200, {
      "Content-Type": asset[1],
      "Content-Length": body.length,
    }).end(request.method === "HEAD" ? undefined : body);
  } catch (error) {
    if (error.code === "ENOENT") response.writeHead(404).end();
    else response.writeHead(500).end();
  }
});

server.on("error", (error) => {
  console.error("Could not start the wallet console:", error.message);
  process.exitCode = 1;
});
server.listen(PORT, HOST, () => {
  console.log("BVCC Quantum Wallet console (firmware 0.10.1) at http://" + HOST + ":" + PORT);
});
