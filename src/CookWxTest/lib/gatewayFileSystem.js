'use strict'

// Node宿主验证使用真实异步文件系统；微信运行时验证仍直接用wx文件系统。
const fs = require('node:fs/promises')

function createFileSystem() {
  const handles = new Map()
  let serial = 0
  const run = (options, work) => Promise.resolve().then(work).then(value => options.success(value || {}),
    error => options.fail({ errMsg: error.message }))
  return {
    open(options) { run(options, async () => {
      const handle = await fs.open(options.filePath, options.flag)
      const fd = String(++serial)
      handles.set(fd, handle)
      return { fd }
    }) },
    close(options) { run(options, async () => {
      const handle = handles.get(options.fd)
      if (!handle) throw new Error('closed file')
      await handle.close()
      handles.delete(options.fd)
    }) },
    read(options) { run(options, async () => {
      const bytes = new Uint8Array(options.arrayBuffer)
      const result = await handles.get(options.fd).read(bytes, options.offset, options.length, options.position)
      return { bytesRead: result.bytesRead, arrayBuffer: options.arrayBuffer }
    }) },
    write(options) { run(options, async () => {
      const result = await handles.get(options.fd).write(new Uint8Array(options.data), options.offset, options.length, options.position)
      return { bytesWritten: result.bytesWritten }
    }) },
    fstat(options) { run(options, async () => ({ stats: await handles.get(options.fd).stat() })) },
    stat(options) { run(options, async () => ({ stats: await fs.stat(options.path) })) },
    appendFile(options) { run(options, () => fs.appendFile(options.filePath, new Uint8Array(options.data))) },
    readFile(options) { run(options, async () => {
      const handle = await fs.open(options.filePath, 'r')
      try {
        const bytes = new Uint8Array(options.length)
        const result = await handle.read(bytes, 0, bytes.length, options.position)
        return { data: bytes.buffer.slice(0, result.bytesRead) }
      } finally { await handle.close() }
    }) },
    mkdir(options) { run(options, () => fs.mkdir(options.dirPath, { recursive: options.recursive })) },
    access(options) { run(options, () => fs.access(options.path)) },
    rename(options) { run(options, () => fs.rename(options.oldPath, options.newPath)) },
    unlink(options) { run(options, () => fs.unlink(options.filePath)) },
    count() { return handles.size }
  }
}

module.exports = { createFileSystem }