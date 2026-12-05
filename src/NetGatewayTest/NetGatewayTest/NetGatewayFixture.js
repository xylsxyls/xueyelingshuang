'use strict';
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const verified = new Map();
let ownedScope = '';
let cleanupExecutable = '';

// Only the standalone invocation that created a scope may remove its test leases.
// In a batch, the native supervisor owns the inherited scope and waits for its whole tree.
function cleanupOwnedScope() {
    if (!ownedScope || process.platform === 'win32') return;
    try {
        if (!cleanupExecutable) throw new Error('No verified scope cleanup executable');
        verify(cleanupExecutable);
        const result = spawnSync(cleanupExecutable, ['--cleanup-fixture-scope'], {
            env: Object.assign({}, process.env, { NET_GATEWAY_TEST_SCOPE: ownedScope }),
            windowsHide: true, encoding: 'utf8', timeout: 5000, maxBuffer: 65536
        });
        if (result.error || result.signal || result.status !== 0) throw new Error('Owned fixture lease cleanup failed');
        ownedScope = '';
    } catch (error) {
        console.error(error.stack || error);
        process.exitCode = 1;
    }
}

// One Node invocation owns one inherited namespace; every child shares its fixture roles.
function scope(output) {
    if (!process.env.NET_GATEWAY_TEST_CONTROL_ROOT && output) {
        const directory = path.resolve(output);
        if (!fs.statSync(directory).isDirectory()) throw new Error("Fixture output must already exist");
        process.env.NET_GATEWAY_TEST_CONTROL_ROOT = path.join(directory, "control");
    }
    if (!process.env.NET_GATEWAY_TEST_SCOPE) {
        ownedScope = crypto.randomBytes(16).toString('hex');
        process.env.NET_GATEWAY_TEST_SCOPE = ownedScope;
        // Owned child streams keep the event loop alive until their close notifications.
        if (process.platform !== 'win32') process.once('beforeExit', cleanupOwnedScope);
    }
    if (!/^[0-9a-fA-F]{32}$/.test(process.env.NET_GATEWAY_TEST_SCOPE)) throw new Error('Invalid gateway fixture scope');
    return process.env.NET_GATEWAY_TEST_SCOPE;
}

// Manager paths must identify the isolated test build before it may acquire any role.
function verify(executable, environment) {
    scope();
    const filename = path.resolve(executable);
    const roles = { NetClientManagerGuard: 'Guard', NetClientManager: 'Client', NetServerManager: 'Server', Guard: 'Guard', NetGatewayTest: 'Test', NetGatewayTestNode: 'Test', NetGatewayTestClient: 'Test', AccountServer: 'Account', SplitViewerServer: 'Product', LumaPlayerServer: 'Product', PdfReaderServer: 'Product' };
    const match = /^(NetClientManagerGuard|NetClientManager|NetServerManager|Guard|NetGatewayTestNode|NetGatewayTestClient|NetGatewayTest|AccountServer|SplitViewerServer|LumaPlayerServer|PdfReaderServer)(?:[0-9]+(?:[.][0-9]+)*)?(?:[.]exe)?$/i.exec(path.basename(filename));
    if (!match) throw new Error('Expected an isolated gateway fixture executable: ' + filename);
    const name = Object.keys(roles).find(value => value.toLowerCase() === match[1].toLowerCase());
    const stat = fs.statSync(filename);
    const identity = stat.size + ':' + stat.mtimeMs;
    if (verified.get(filename) === identity) return;
    const result = spawnSync(filename, ['--fixture-selfcheck'], { env: Object.assign({}, process.env, environment),
        windowsHide: true, encoding: 'utf8', timeout: 5000, maxBuffer: 65536 });
    if (result.error || result.status !== 0 || result.signal ||
        result.stdout.trim() !== 'NET_GATEWAY_ISOLATED_FIXTURE ' + roles[name]) {
        throw new Error('Executable is not the required isolated fixture: ' + filename);
    }
    verified.set(filename, identity);
    if (ownedScope && process.platform !== 'win32') {
        cleanupExecutable = name === 'NetGatewayTest' ? filename :
            path.join(path.dirname(filename), 'NetGatewayTest1.0');
    }
}

// Query only the public root compiled into the matching test executable.
function publicAuthority(server) {
    const executable = path.join(path.dirname(server),
        process.platform === 'win32' ? 'NetGatewayTest1.0.exe' : 'NetGatewayTest1.0');
    verify(executable);
    const result = spawnSync(executable, ['--fixture-authority'], {
        windowsHide: true, encoding: 'utf8', timeout: 5000, maxBuffer: 65536
    });
    if (result.error || result.signal || result.status !== 0 ||
        !result.stdout.includes('BEGIN CERTIFICATE') || result.stdout.includes('PRIVATE KEY')) {
        throw new Error('Cannot read isolated public authority');
    }
    return result.stdout;
}

module.exports = { scope, verify, publicAuthority };