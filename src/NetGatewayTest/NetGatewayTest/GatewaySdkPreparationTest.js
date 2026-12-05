'use strict';

const fs = require('node:fs');
const path = require('node:path');
const { spawnSync } = require('node:child_process');
const assert = require('node:assert/strict');

/** 在独占输出镜像执行真实准备脚本，构建器只记录命令。 */
function run(repository, bash, output) {
    assert.ok(path.isAbsolute(repository) && path.isAbsolute(bash) && path.isAbsolute(output));
    fs.mkdirSync(output);
    const mirror = path.join(output, 'repository');
    const project = path.join(mirror, 'src', 'NetGatewayTest');
    fs.mkdirSync(project, { recursive: true });
    for (const file of ['version_debug.sh', 'version_release.sh']) {
        fs.copyFileSync(path.join(repository, 'src', 'NetGatewayTest', file), path.join(project, file));
    }
    for (const library of ['NetPeer', 'NetInterface', 'NetWork', 'NetSender', 'ProcessWork', 'ProtoMessageManager']) {
        const source = path.join(repository, 'src', library, library, 'src');
        const target = path.join(mirror, 'src', library, library, 'src');
        fs.mkdirSync(target, { recursive: true });
        for (const name of fs.readdirSync(source)) {
            if (/\.(h|inl)$/.test(name)) fs.copyFileSync(path.join(source, name), path.join(target, name));
        }
    }
    const toolDir = path.join(mirror, 'tools');
    fs.mkdirSync(toolDir);
    // 控制宿主查询结果，以便同一台机器检查 macOS 的默认架构。
    fs.writeFileSync(path.join(toolDir, 'thirdparty.sh'),
        '#!/bin/sh\n[ "$1" = "--host-platform" ] || exit 2\nprintf "%s\\n" "$NET_TEST_HOST"\n');
    const cloud = path.join(output, 'cloud.sh');
    fs.writeFileSync(cloud, '#!/bin/sh\n' +
        'name=$1; if [ "$name" = "--before" ]; then name=$2; fi\n' +
        'printf "%s" "$1" >> "$NET_TEST_COMMANDS"\nshift\n' +
        'for arg do printf "\\t%s" "$arg" >> "$NET_TEST_COMMANDS"; done\n' +
        'printf "\\n" >> "$NET_TEST_COMMANDS"\n' +
        'if [ "$name" = "$NET_TEST_FAIL" ]; then exit 19; fi\n',
        { flag: 'wx' });
    fs.chmodSync(cloud, 0o700);
    const targets = ['32', '64', 'arm32', 'arm64', 'wasm32', 'wasm64', 'android32', 'android64',
        'mac-intel64', 'mac-apple-silicon64', 'iOS-arm64', 'iOS-intel-simulator64', 'iOS-apple-silicon-simulator64'];
    const rows = [];
    function execute(config, label, args, code, fail = '', wrongLayout = false, host = 'windows') {
        const dir = path.join(output, config + '-' + label);
        fs.mkdirSync(dir);
        const sdk = path.join(dir, 'sdk');
        const bit = args[0] || '64';
        const portable = /^(wasm|android|iOS-)/.test(bit);
        const include = path.join(sdk, 'include', /^wasm/.test(bit) && !wrongLayout ? 'wasm' : '');
        const libraries = portable ? ['NetPeer', 'NetInterface', 'ProtoMessageManager'] :
            ['NetPeer', 'NetInterface', 'NetWork', 'NetSender', 'ProcessWork', 'ProtoMessageManager'];
        for (const library of libraries) {
            fs.mkdirSync(path.join(include, library), { recursive: true });
            fs.writeFileSync(path.join(include, library, library + 'Macro.h'), '// SDK marker');
        }
        const log = path.join(dir, 'commands.txt');
        const child = spawnSync(bash, [path.join(project, 'version_' + config + '.sh'), ...args],
            { windowsHide: true, timeout: 15000, encoding: 'utf8', env: { ...process.env,
                CLOUD_REBUILD: cloud.replace(/\\/g, '/'), CLOUD_REBUILD_SDK_ROOT: sdk.replace(/\\/g, '/'),
                NET_TEST_COMMANDS: log.replace(/\\/g, '/'), NET_TEST_FAIL: fail, NET_TEST_HOST: host } });
        assert.equal(child.status, code, String(child.error || child.stderr));
        const actual = fs.existsSync(log) ? fs.readFileSync(log, 'utf8').trim().split(/\r?\n/).map(s => s.split('\t')) : [];
        rows.push({ config, label, exit: child.status, commands: actual });
        return { actual, sdk, include };
    }
    for (const config of ['debug', 'release']) {
        for (const target of targets.concat('default')) {
            const bits = target === 'default' ? '64' : target;
            const portable = /^(wasm|android|iOS-)/.test(bits);
            const dependencies = portable ? ['NetPeer', 'PlatformTest'] : ['NetWork', 'LibuvTcp', ...(['32', '64'].includes(bits) ? ['CDump'] : []), 'NetSender', 'PlatformTest'];
            const result = execute(config, target, target === 'default' ? [] : [bits], 0);
            assert.deepEqual(result.actual, dependencies.map(name => /^(android|iOS-)/.test(bits) ?
                ['--before', name, bits, 'lib', config, 'only'] : [name, bits, 'lib', config, 'same']));
            for (const [library, name] of [['NetPeer', 'NetSessionState.h'], ['NetInterface', 'NetSessionState.h'],
                ['ProtoMessageManager', 'ProtoMessage.pb.h']]) {
                const expected = fs.readFileSync(path.join(mirror, 'src', library, library, 'src', name));
                assert.deepEqual(fs.readFileSync(path.join(result.include, library, name)), expected);
            }
            assert.equal(fs.existsSync(path.join(result.sdk, 'include', 'NetSender', 'NetSenderLocalState.h')), !portable);
            assert.equal(fs.existsSync(path.join(result.sdk, 'include', 'ProcessWork', 'ProcessWorkStorage.inl')), !portable);
        }
        for (const host of ['mac-intel', 'mac-apple-silicon']) {
            for (const arg of ['', '64', 'arm64']) {
                const bits = arg === '64' ? 'mac-intel64' : arg === 'arm64' ? 'mac-apple-silicon64' : host + '64';
                const { actual } = execute(config, host + '-' + (arg || 'default'), arg ? [arg] : [], 0, '', false, host);
                assert.deepEqual(actual, ['NetWork', 'LibuvTcp', 'NetSender', 'PlatformTest'].map(name => [name, bits, 'lib', config, 'same']));
            }
        }
        const mobileFailure = execute(config, 'mobile-failure', ['android64'], 19, 'PlatformTest');
        assert.deepEqual(mobileFailure.actual, ['NetPeer', 'PlatformTest'].map(name => ['--before', name, 'android64', 'lib', config, 'only']));
        assert.ok(!fs.existsSync(path.join(mobileFailure.include, 'NetPeer', 'NetSessionState.h')));
        for (const target of ['wasm32', 'wasm64']) {
            const rejected = execute(config, target + '-native-layout', [target], 1, '', true);
            assert.ok(!fs.existsSync(path.join(rejected.include, 'NetPeer', 'NetSessionState.h')));
            assert.ok(!fs.existsSync(path.join(rejected.sdk, 'include', 'wasm')));
        }
        assert.deepEqual(execute(config, 'invalid', ['unknown'], 2).actual, []);
        assert.deepEqual(execute(config, 'extra', ['64', 'dll'], 2).actual, []);
        const stopped = execute(config, 'failure', ['wasm32'], 19, 'NetPeer');
        assert.deepEqual(stopped.actual, [['NetPeer', 'wasm32', 'lib', config, 'same']]);
        assert.ok(!fs.existsSync(path.join(stopped.include, 'NetPeer', 'NetSessionState.h')));
    }
    // 预构建 SDK 可以单独补齐白盒头；不应触发依赖编译。
    for (const [target, mode] of [['64', 'desktop'], ['android64', 'portable'], ['wasm64', 'wasm']]) {
        const sdk = path.join(output, 'release-' + target, 'sdk');
        const include = mode === 'wasm' ? path.join(sdk, 'include', 'wasm') : path.join(sdk, 'include');
        const header = path.join(include, 'NetPeer', 'NetSessionState.h');
        fs.unlinkSync(header);
        const child = spawnSync(bash, [path.join(project, 'version_release.sh'), '--headers-only', sdk, mode],
            { windowsHide: true, timeout: 15000, encoding: 'utf8',
                env: { ...process.env, CLOUD_REBUILD: path.join(output, 'no-builder') } });
        assert.equal(child.status, 0, String(child.error || child.stderr));
        assert.deepEqual(fs.readFileSync(header), fs.readFileSync(path.join(mirror, 'src', 'NetPeer', 'NetPeer', 'src', 'NetSessionState.h')));
        rows.push({ config: 'release', label: 'headers-only-' + mode, exit: child.status, commands: [] });
    }
    fs.writeFileSync(path.join(output, 'result.json'), JSON.stringify({ pass: true, cases: rows.length, rows }, null, 2), { flag: 'wx' });
    console.log('GATEWAY_SDK_PREPARATION_PASS cases=' + rows.length);
}

if (require.main === module) {
    try {
        assert.equal(process.argv.length, 5, 'Arguments: repository bash output');
        run(...process.argv.slice(2));
    } catch (error) {
        console.error(error.stack || error);
        process.exitCode = 1;
    }
}
module.exports = run;