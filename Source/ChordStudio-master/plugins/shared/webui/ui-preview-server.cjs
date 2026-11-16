const fs = require("fs");
const path = require("path");

const pidFile = path.resolve(__dirname, "../../../../.deps/ui-audit-server.pid");
fs.writeFileSync(pidFile, String(process.pid));

process.argv = [process.argv[0], "vite", "--host", "127.0.0.1", "--port", "5199"];
import("./node_modules/vite/bin/vite.js");
