const test = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const vm = require('node:vm')
const { EventEmitter } = require('node:events')
const { CookGatewayFileIo } = require('../lib/wasmProject').load('utils/cookGatewayFileIo')
const { createFileSystem } = require('../lib/gatewayFileSystem')

function fileIoFixture(fallback = false) {
  const root = path.resolve(__dirname, '../../temp/CookWxTest')
  fs.mkdirSync(root, { recursive: true })
  const directory = fs.mkdtempSync(path.join(root, 'file-io-check-'))
  const host = createFileSystem()
  if (fallback) delete host.readFile
  return { directory, host, io: new CookGatewayFileIo(host, path.join(directory, 'owned.part'), path.join(directory, 'final.bin'), false) }
}

for (const fallback of [false, true]) test('真实文件独立读回校验后关闭并提交，保留FD兼容路径：' + fallback, async () => {
  const { io, host } = fileIoFixture(fallback)
  await io.open()
  const expected = Uint8Array.from([0, 255, 13, 10, 5])
  await io.write(0, expected)
  await io.flush()
  await io.close()
  await io.commit()
  await io.removeUncommitted()
  assert.deepEqual(fs.readFileSync(io.destination), Buffer.from(expected))
  assert.equal(host.count(), 0)
})

test('独占创建失败不能删除别的任务留下的文件', async () => {
  const { io } = fileIoFixture()
  fs.writeFileSync(io.temporary, 'existing owner')
  await assert.rejects(io.open(), /EEXIST/)
  await io.removeUncommitted()
  assert.equal(fs.readFileSync(io.temporary, 'utf8'), 'existing owner')
})

test('文件内容改变时拒绝ACK，取消后不留下打开句柄', async () => {
  const { io, host } = fileIoFixture()
  await io.open()
  await io.write(0, Uint8Array.from([1, 2, 3]))
  fs.writeFileSync(io.temporary, Buffer.from([1, 9, 3]))
  await assert.rejects(io.flush(), /内容不能重新确认/)
  await io.removeUncommitted()
  assert.equal(host.count(), 0)
  assert.equal(fs.existsSync(io.temporary), false)
})

test('已确认前缀之外出现多余尾部时拒绝最终发布', async () => {
  const { io, host } = fileIoFixture()
  await io.open()
  await io.write(0, Uint8Array.from([1, 2, 3]))
  fs.appendFileSync(io.temporary, Buffer.from([4]))
  await io.flush()
  await io.close()
  await assert.rejects(io.commit(), /长度不一致/)
  assert.equal(fs.existsSync(io.destination), false)
  await io.removeUncommitted()
  assert.equal(host.count(), 0)
})