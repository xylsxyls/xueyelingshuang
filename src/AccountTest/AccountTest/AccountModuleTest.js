'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const crypto = require('node:crypto');

/** 验证独立生成模块的公开ABI；测试宿主不安装网络或进程启动能力
@param [in] sdkRoot 已准备的同一位数Account SDK
@return 完成全部检查的Promise，失败抛出
*/
async function RunModule(sdkRoot)
{
    const root = path.resolve(sdkRoot);
    const entry = path.join(root, 'include/Account/AccountAPI.js');
    const factory = require(entry);
    const protocol = require(path.join(root, 'include/Account/AccountProtocol.js'));
    const bytes = fs.readFileSync(path.join(root, 'lib', factory.sdk.wasm));
    assert.equal(crypto.createHash('sha256').update(bytes).digest('hex'), factory.sdk.wasmSha256);
    assert.ok(factory.sdk.bits === 32 || factory.sdk.bits === 64);
    const core = await factory({ wasmBinary: bytes });
    assert.equal(typeof core._accountClientBindRuntimeSender, 'undefined');
    assert.ok(!Object.keys(core).some(name => /^_(netPeer|netWork|netSender|netInterface)/.test(name)));
    // 协议编号始终是uint64；wasm32拆两字，Memory64直接使用BigInt。
    const words = value => factory.sdk.bits === 64 ? [value] :
        [Number(value & 0xffffffffn), Number(value >> 32n)];
    const scratch = Number(core._malloc(16416));
    assert.ok(Number.isSafeInteger(scratch) && scratch > 0);
    let checks = 0;
    try
    {
        for (const product of [101, 102, 103])
        {
            let client = 0;
            try
            {
                assert.equal(core._accountClientCreate(product, scratch), protocol.ACCOUNT_OK);
                const view = new DataView(core.HEAPU8.buffer);
                client = factory.sdk.bits === 64 ? Number(view.getBigUint64(scratch, true)) : view.getUint32(scratch, true);
                assert.ok(Number.isSafeInteger(client) && client > 0);
                const generation = 0x1234567876543210n;
                const id = 0x1234567889abcdefn;
                assert.equal(core._accountClientSetConnection(client, ...words(generation)), protocol.ACCOUNT_OK);
                assert.equal(core._accountClientRequest(client, protocol.ACCOUNT_QUERY_CHANNELS, 0, 0, 5000, scratch + 8), -7);
                const build = (output, size) => core._accountClientBuildRequest(client, protocol.ACCOUNT_QUERY_CHANNELS,
                    ...words(id), 0, 0, output, size, scratch + 16);
                assert.equal(build(0, 0), -4);
                assert.equal(core._accountClientCancel(client, ...words(id)), protocol.ACCOUNT_NOT_FOUND);
                const size = new DataView(core.HEAPU8.buffer).getUint32(scratch + 16, true);
                assert.ok(size > 0 && size <= 8192);
                core.HEAPU8.fill(0xa5, scratch + 32, scratch + 32 + size);
                assert.equal(build(scratch + 32, size - 1), -4);
                assert.equal(core.HEAPU8[scratch + 32], 0xa5);
                assert.equal(build(scratch + 32, size), 0);
                assert.equal(core._accountClientCancel(client, ...words(id)), protocol.ACCOUNT_OK);
                assert.equal(core._accountClientCancel(client, ...words(id)), protocol.ACCOUNT_NOT_FOUND);
                assert.notEqual(core._accountClientApplyResponse(client, ...words(generation), ...words(id),
                    protocol.ACCOUNT_QUERY_CHANNELS, 0, 0, 0), protocol.ACCOUNT_OK);
                const nextId = id + 1n;
                assert.equal(core._accountClientBuildRequest(client, protocol.ACCOUNT_QUERY_CHANNELS,
                    ...words(nextId), 0, 0, scratch + 32, 8192, scratch + 16), 0);
                assert.equal(core._accountClientSetConnection(client, ...words(0n)), protocol.ACCOUNT_OK);
                assert.notEqual(core._accountClientApplyResponse(client, ...words(generation), ...words(nextId),
                    protocol.ACCOUNT_QUERY_CHANNELS, 0, 0, 0), protocol.ACCOUNT_OK);
                ++checks;
            }
            finally
            {
                if (client)
                {
                    core._accountClientDestroy(client);
                }
            }
        }
    }
    finally
    {
        core._free(scratch);
    }
    console.log('ACCOUNT_MODULE_ABI bits=' + factory.sdk.bits + ' products=' + checks + ' PASS');
}

if (process.argv.length < 3)
{
    console.error('Usage: node AccountModuleTest.js <SDK-root> [<SDK-root> ...]');
    process.exitCode = 2;
}
else
{
    (async () =>
    {
        for (const root of process.argv.slice(2))
        {
            await RunModule(root);
        }
    })().catch(error => { console.error(error); process.exitCode = 1; });
}