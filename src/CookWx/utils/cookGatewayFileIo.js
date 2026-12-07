'use strict'

// 微信异步文件宿主。协议、摘要和流控仍使用共享C++核心。
// write完成后另开路径读回，确认文件系统可重新读取已写内容；不声称具有未提供的fsync能力，
// 也不把这些ACK存为跨应用重启/断电恢复检查点。
class CookGatewayFileIo {
  constructor(fs, temporary, destination, sender) {
    this.fs = fs
    this.temporary = temporary
    this.destination = destination
    this.sender = !!sender
    this.fd = null
    this.lastWrite = null
    this.length = 0
    this.committed = false
    this.opened = false
    this.ownsTemporary = false
    // Two blocks per write leave the other half of the four-block network
    // window in flight, overlapping reception with host write/readback.
    this.maxWriteBytes = this.sender ? 65536 : 131072
    this.pathReads = !this.sender && ['readFile', 'stat'].every(name => typeof fs[name] === 'function')
  }

  call(name, options) {
    return new Promise((resolve, reject) => {
      if (typeof this.fs[name] !== 'function') { reject(new Error('当前微信版本不支持所需文件操作')); return }
      this.fs[name](Object.assign({}, options, { success: resolve,
        fail: error => reject(new Error(error.errMsg || '文件操作失败')) }))
    })
  }

  async open() {
    const result = await this.call('open', { filePath: this.temporary, flag: this.sender ? 'r' : 'wx+' })
    if (result.fd === undefined || result.fd === null) throw new Error('文件未能打开')
    this.fd = result.fd
    this.opened = true
    this.ownsTemporary = !this.sender
  }

  async read(offset, size) {
    if (this.fd === null || !this.opened || !Number.isSafeInteger(offset) || offset < 0 || !Number.isInteger(size) || size < 0 || size > this.maxWriteBytes)
      throw new Error('无效文件读取范围')
    if (!size) return new Uint8Array(0)
    if (this.pathReads) {
      const result = await this.call('readFile', { filePath: this.temporary, position: offset, length: size })
      const bytes = new Uint8Array(result.data)
      if (bytes.length > size) throw new Error('文件读取长度无效')
      return bytes.slice()
    }
    const buffer = new ArrayBuffer(size)
    const result = await this.call('read', { fd: this.fd, arrayBuffer: buffer, offset: 0, length: size, position: offset })
    if (!Number.isInteger(result.bytesRead) || result.bytesRead < 0 || result.bytesRead > size) throw new Error('文件读取长度无效')
    return new Uint8Array(result.arrayBuffer || buffer, 0, result.bytesRead).slice()
  }

  async write(offset, bytes) {
    if (this.fd === null || !this.opened || this.sender || !Number.isSafeInteger(offset) || offset !== this.length ||
        !(bytes instanceof Uint8Array) || bytes.length > this.maxWriteBytes) throw new Error('无效文件写入范围')
    const owned = bytes.slice()
    const result = await this.call('write', { fd: this.fd, data: owned.buffer, offset: 0, length: owned.length, position: offset })
    if (result.bytesWritten !== owned.length) throw new Error('文件写入不完整')
    this.lastWrite = { offset, bytes: owned }
    this.length += owned.length
  }

  async flush() {
    if (this.sender || !this.opened || this.fd === null) throw new Error('文件不处于写入状态')
    // write confirms its byte count; readFile opens an independent handle and
    // verifies the acknowledged prefix. Check whole length before publication,
    // instead of adding another simulator RPC for each bounded write batch.
    if (!this.pathReads) {
      const fd = this.fd
      this.fd = null
      await this.call('close', { fd })
      const reopened = await this.call('open', { filePath: this.temporary, flag: 'r+' })
      if (reopened.fd === undefined || reopened.fd === null) throw new Error('文件不能重新打开')
      this.fd = reopened.fd
      const stat = await this.call('fstat', { fd: this.fd })
      if (!stat.stats || stat.stats.size !== this.length) throw new Error('已写文件长度不一致')
    }
    if (this.lastWrite) {
      const expected = this.lastWrite
      const actual = await this.read(expected.offset, expected.bytes.length)
      if (actual.length !== expected.bytes.length || actual.some((byte, index) => byte !== expected.bytes[index]))
        throw new Error('已写文件内容不能重新确认')
      expected.bytes.fill(0)
      this.lastWrite = null
    }
  }

  async close() {
    this.opened = false
    if (this.fd !== null) {
      const fd = this.fd
      this.fd = null
      await this.call('close', { fd })
    }
    if (this.lastWrite) this.lastWrite.bytes.fill(0)
    this.lastWrite = null
  }

  async commit() {
    if (this.sender || this.opened || this.fd !== null || !this.destination) throw new Error('文件尚未准备好提交')
    if (this.pathReads) {
      const stat = await this.call('stat', { path: this.temporary })
      if (!stat.stats || stat.stats.size !== this.length) throw new Error('已写文件长度不一致')
    }
    await this.call('rename', { oldPath: this.temporary, newPath: this.destination })
    this.committed = true
  }

  async removeUncommitted() {
    await this.close()
    if (this.ownsTemporary && !this.committed) {
      try { await this.call('unlink', { filePath: this.temporary }) } catch (_) { /* 文件尚未建立或已被本任务回收。 */ }
    }
  }
}

module.exports = { CookGatewayFileIo }