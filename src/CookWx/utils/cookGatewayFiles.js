'use strict'
const { readPointer } = require('../network/WasmMemory')

const { NetWxFileFlow } = require('../network/NetWxFileFlow')
const { CookGatewayFileIo } = require('./cookGatewayFileIo')
const V = require('./cookGatewayValues')

function logicalUri(value) {
  const text = String(value || '')
  const uri = text.startsWith('/api/') ? text : text.startsWith('cook://gateway/api/') ? text.slice(14) : ''
  if (!uri || V.encode(uri).length > 512 || /[\r\n\0#\\]/.test(uri)) throw new Error('无效媒体资源地址')
  return uri
}

// 有界宿主队列；控制体、摘要、DATA/ACK均交给同一份Wasm核心。
class CookGatewayFiles {
  constructor(client) {
    this.client = client
    this.active = new Set()
    this.queue = []
    this.streams = new Map()
    this.serial = 0
    this.opening = 0
  }

  fs() {
    return this.client.options.fileSystem || wx.getFileSystemManager()
  }

  root() {
    return this.client.options.fileRoot || wx.env.USER_DATA_PATH
  }

  accept(frame, connection) {
    const flow = this.streams.get(frame.requestLow + ':' + frame.requestHigh)
    // OPEN回应之后同轮可能已有DATA；等Promise安装流，不丢掉首块。
    return flow && (!connection || flow.client === connection) ? flow.accept(frame) : this.opening === 0
  }

  cancelAll() {
    this.queue.slice().forEach(job => job.abort())
    this.active.forEach(job => job.abort())
  }

  enqueue(work, timeout) {
    let resolve, reject
    const promise = new Promise((yes, no) => { resolve = yes; reject = no })
    const job = { cancelled: false, flow: null, pending: null, timer: null, running: false,
      abort: () => {
        if (job.cancelled) return
        job.cancelled = true
        if (job.pending) job.pending.cancel()
        if (job.flow) job.flow.cancel()
        if (!job.running) {
          const index = this.queue.indexOf(job)
          if (index >= 0) this.queue.splice(index, 1)
          clearTimeout(job.timer)
          reject(new Error('文件传输已取消'))
        }
      },
      start: async () => {
        job.running = true
        try { resolve(await work(job)) } catch (error) { reject(error) }
        finally {
          clearTimeout(job.timer)
          this.active.delete(job)
          this.pump()
        }
      } }
    promise.abort = job.abort
    if (this.queue.length >= 32) { reject(new Error('文件请求队列已满')); return promise }
    job.timer = setTimeout(job.abort, Math.max(1000, Math.min(600000, timeout || 120000)))
    this.queue.push(job)
    this.pump()
    return promise
  }

  pump() {
    while (this.active.size < 2 && this.queue.length) {
      const job = this.queue.shift()
      this.active.add(job)
      job.start()
    }
  }

  check(job) {
    if (job.cancelled) throw new Error('文件传输已取消')
  }

  metadata(bytes) {
    const module = this.client.runtime.module
    if (!(bytes instanceof Uint8Array) || bytes.length !== 160) throw new Error('文件授权长度无效')
    const memory = module._malloc(320)
    if (!memory) throw new Error('文件内存不足')
    try {
      module.HEAPU8.set(bytes, memory + 128)
      if (module._netPeerFileInfoFields(memory + 128, bytes.length, memory, memory + 48, memory + 64, memory + 96) < 0)
        throw new Error('文件授权无效')
      const fields = module.HEAPU32.slice(memory >>> 2, (memory + 48) >>> 2)
      const total = fields[4] + fields[5] * 4294967296
      if (!Number.isSafeInteger(total) || total > 104857600 || fields[1] !== 2 || fields[6] || fields[7])
        throw new Error('文件大小或状态无效')
      return { total, stream: [fields[8], fields[9]] }
    } finally { module.HEAPU8.fill(0, memory, memory + 320); module._free(memory) }
  }

  async open(job, operation, key, total, hash) {
    this.check(job)
    // The OPEN request carries the current session authorization. CookServer
    // validates it with AccountServer before granting this particular stream;
    // a separate client-side state query adds no authorization guarantee.
    const session = await this.client.ensureConnected()
    const network = typeof session.connection === 'function' ? session.connection() : session
    const randomValue = await this.client.runtime.randomSource(16)
    const transfer = V.binary(randomValue)
    if (!transfer || transfer.length !== 16 || !transfer.some(byte => byte !== 0)) throw new Error('文件随机标识不可用')
    this.check(job)
    const authorization = this.client.account.authorization()
    const resource = V.encode(key)
    const module = this.client.runtime.module
    const memory = module._malloc(6000)
    if (!memory) { authorization.fill(0); throw new Error('文件内存不足') }
    let wire
    try {
      module.HEAPU8.fill(0, memory, memory + 6000)
      module.HEAPU32.set([operation, 65536, 4, total >>> 0, Math.floor(total / 4294967296)], memory >>> 2)
      module.HEAPU8.set(transfer, memory + 32)
      if (hash) module.HEAPU8.set(hash, memory + 80)
      module.HEAPU8.set(resource, memory + 128)
      module.HEAPU8.set(authorization, memory + 640)
      const result = module._netPeerFileControlEncode(memory, memory + 32, memory + 48, memory + 80,
        memory + 128, resource.length, memory + 640, authorization.length, memory + 2800, 2680, memory + 5600)
      if (result < 0) throw new Error('文件请求构造失败：' + result)
      const size = module.HEAPU32[(memory + 5600) >>> 2]
      wire = module.HEAPU8.slice(memory + 2800, memory + 2800 + size)
    } finally {
      authorization.fill(0)
      module.HEAPU8.fill(0, memory, memory + 6000)
      module._free(memory)
    }
    try {
      ++this.opening
      job.pending = network.request(this.client.product, operation, wire, 60000)
      const bytes = await job.pending
      try { return { network, bytes, info: this.metadata(bytes), waiting: true } }
      catch (error) { network.fail(error); throw error }
    } catch (error) { --this.opening; throw error }
    finally { wire.fill(0); job.pending = null }
  }

  async flow(job, opened, sender, io, progress) {
    const key = opened.info.stream[0] + ':' + opened.info.stream[1]
    try {
      job.flow = new NetWxFileFlow(opened.network, opened.bytes, this.client.product, sender, io)
      this.streams.set(key, job.flow)
      this.releaseGrant(opened)
      opened.network.schedulePump()
      if (job.cancelled) job.flow.cancel()
      job.flow.poll()
      let progressTimer = null
      if (progress) {
        const poll = () => {
          if (job.flow.done()) return
          if (job.flow.handle) {
            const module = this.client.runtime.module
            const memory = module._malloc(320)
            if (memory) {
              try {
                if (module._netPeerFileFlowSnapshotWire(job.flow.handle, memory, 160, memory + 304) >= 0 &&
                    module._netPeerFileInfoFields(memory, 160, memory + 160, memory + 208, memory + 224, memory + 256) >= 0) {
                  const fields = module.HEAPU32.slice((memory + 160) >>> 2, (memory + 208) >>> 2)
                  const written = fields[6] + fields[7] * 4294967296
                  try {
                    progress({ progress: Math.floor(opened.info.total ? written * 100 / opened.info.total : 100),
                      totalBytesWritten: written, totalBytesExpectedToWrite: opened.info.total })
                  } catch (error) { job.flow.cancel(-4) }
                }
              } finally { module.HEAPU8.fill(0, memory, memory + 320); module._free(memory) }
            }
          }
          if (!job.flow.closed) progressTimer = setTimeout(poll, 40)
        }
        poll()
      }
      try {
        const terminal = await job.flow.wait()
        if (job.cancelled) throw new Error('文件传输已取消')
        if (terminal !== 0) throw job.flow.error || new Error('文件传输失败：' + terminal)
      } finally { clearTimeout(progressTimer) }
    } finally {
      this.releaseGrant(opened)
      if (this.streams.get(key) === job.flow) this.streams.delete(key)
      opened.bytes.fill(0)
    }
  }

  releaseGrant(opened) {
    if (opened.waiting) { opened.waiting = false; --this.opening }
  }

  async hash(job, io, size) {
    const module = this.client.runtime.cookWire
    const memory = module._malloc(65584)
    if (!memory) throw new Error('文件摘要内存不足')
    let handle = 0
    try {
      if (module._cookHashCreate(memory) < 0) throw new Error('文件摘要初始化失败')
      handle = readPointer(module, memory)
      for (let offset = 0; offset < size; offset += 65536) {
        this.check(job)
        const bytes = await io.read(offset, Math.min(65536, size - offset))
        if (bytes.length !== Math.min(65536, size - offset)) throw new Error('本地文件读取不完整')
        module.HEAPU8.set(bytes, memory + 48)
        if (module._cookHashUpdate(handle, memory + 48, bytes.length) < 0) throw new Error('文件摘要计算失败')
      }
      if (module._cookHashFinish(handle, memory + 8, 32) < 0) throw new Error('文件摘要计算失败')
      return module.HEAPU8.slice(memory + 8, memory + 40)
    } finally {
      if (handle) module._cookHashDestroy(handle)
      module.HEAPU8.fill(0, memory, memory + 65584)
      module._free(memory)
    }
  }

  upload(filePath, uploadId, size, progress) {
    if (!/^[0-9a-fA-F]{32}$/.test(uploadId) || !Number.isSafeInteger(size) || size <= 0 || size > 104857600)
      return Promise.reject(new Error('上传任务或文件大小无效'))
    return this.enqueue(async job => {
      const io = new CookGatewayFileIo(this.fs(), filePath, '', true)
      try {
        await io.open()
        const stat = await io.call('fstat', { fd: io.fd })
        if (!stat.stats || stat.stats.size !== size) throw new Error('本地文件大小已改变')
        const hash = await this.hash(job, io, size)
        let opened
        try { opened = await this.open(job, 60001, 'upload/' + uploadId, size, hash) } finally { hash.fill(0) }
        await this.flow(job, opened, true, io, progress)
      } finally { await io.close() }
    }, 600000)
  }

  download(options, headers, progress) {
    return this.enqueue(async job => {
      const uri = logicalUri(options.url)
      const response = await this.client.request({ url: uri, method: 'GET', fileInfo: true, timeout: 60000,
        isCancelled: () => job.cancelled, onPending: pending => { job.pending = pending } })
      job.pending = null
      this.check(job)
      if (headers) headers({ header: response.header })
      if (response.statusCode !== 200) throw new Error(response.data && response.data.message || '媒体资源不可用')
      const mime = response.contentType || ''
      const suffix = mime.includes('jpeg') ? '.jpg' : mime.includes('png') ? '.png' : mime.includes('audio') ? '.wav' : '.mp4'
      const fs = this.fs()
      const folder = this.root() + '/cook-gateway-media'
      const adapter = new CookGatewayFileIo(fs, '', '', false)
      try { await adapter.call('mkdir', { dirPath: folder, recursive: true }) } catch (error) {
        await adapter.call('access', { path: folder })
      }
      const destination = options.filePath || folder + '/file-' + Date.now() + '-' + (++this.serial) + suffix
      const root = this.root() + '/'
      if (!destination.startsWith(root) || /(?:^|[\\/])\.\.(?:[\\/]|$)/.test(destination)) throw new Error('下载路径不在应用目录内')
      const temporary = destination + '.part-' + (++this.serial)
      const io = new CookGatewayFileIo(fs, temporary, destination, false)
      try {
        await io.open()
        if (response.bytes && response.bytes.length) {
          if (!mime.startsWith('image/') || response.bytes.length > 786432) throw new Error('预检返回了无效文件体')
          for (let offset = 0; offset < response.bytes.length; offset += 65536) {
            this.check(job)
            await io.write(offset, response.bytes.slice(offset, offset + 65536))
          }
          await io.flush()
          await io.close()
          this.check(job)
          await io.commit()
          if (progress) progress({ progress: 100, totalBytesWritten: response.bytes.length, totalBytesExpectedToWrite: response.bytes.length })
        } else {
          const opened = await this.open(job, 60002, uri, 0, null)
          if (options.maxBytes && opened.info.total > options.maxBytes) {
            // 撤销后等待宿主关闭句柄，再回收临时文件。
            job.cancelled = true
            try { await this.flow(job, opened, false, io, null) } catch (_) { /* 已明确撤销。 */ }
            throw new Error('文件超过下载大小限制')
          }
          await this.flow(job, opened, false, io, progress)
        }
        return { statusCode: 200, filePath: destination, tempFilePath: destination, header: response.header }
      } finally { await io.removeUncommitted() }
    }, options.timeout || 120000)
  }
}

module.exports = { CookGatewayFiles, logicalUri }