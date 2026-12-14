// Call with the JSON object already parsed by a Claude Code status line.
// No stdin, terminal output or external dependencies. Safe to ignore the result.
const { createHash } = require('node:crypto')
const http = require('node:http')

module.exports = function reportContext(data, port = 47824) {
  const id = data?.session_id
  const used = data?.context_window?.used_percentage
  if (typeof id !== 'string' || !id.length || id.length > 4096 ||
      !Number.isFinite(used) || used < 0 || used > 100 ||
      !Number.isInteger(port) || port < 1 || port > 65535) {
    return Promise.resolve(false)
  }

  const body = JSON.stringify({
    session_id: 'claude-' + createHash('sha256').update(id).digest('hex').slice(0, 24),
    used_percentage: Math.round(used)
  })
  return new Promise(resolve => {
    const req = http.request({
      host: '127.0.0.1', port, path: '/context', method: 'POST', agent: false,
      headers: { 'Content-Type': 'application/json', 'Content-Length': Buffer.byteLength(body) }
    }, res => {
      res.resume()
      resolve(res.statusCode === 204)
    })
    const deadline = setTimeout(() => req.destroy(), 150)
    req.on('error', () => resolve(false))
    req.on('close', () => {
      clearTimeout(deadline)
      resolve(false)
    })
    req.end(body)
  }).catch(() => false)
}
