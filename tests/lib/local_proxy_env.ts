import http from 'node:http'
import net from 'node:net'
import { AddressInfo } from 'node:net'

interface LocalProxyEnv {
  targetPort: number
  socksPort: number
  close: () => Promise<void>
}

let localEnvPromise: Promise<LocalProxyEnv> | null = null

const createLocalHttpTarget = async () => {
  const server = http.createServer((req, res) => {
    if (req.url === '/health') {
      res.writeHead(200, { 'content-type': 'text/plain' })
      res.end('ok')
      return
    }
    if (req.url === '/ip') {
      res.writeHead(200, { 'content-type': 'application/json' })
      res.end(JSON.stringify({ origin: '127.0.0.1' }))
      return
    }
    res.writeHead(200, { 'content-type': 'text/plain' })
    res.end('hello-from-local-target')
  })
  await new Promise<void>((resolve) => server.listen(0, '127.0.0.1', () => resolve()))
  return server
}

const createLocalSocks5Server = async () => {
  const server = net.createServer((clientSocket) => {
    clientSocket.once('data', (greeting) => {
      // version + nmethods + methods
      if (greeting.length < 3 || greeting[0] !== 0x05) {
        clientSocket.destroy()
        return
      }
      clientSocket.write(Buffer.from([0x05, 0x00]))
      clientSocket.once('data', (request: Buffer) => {
        if (request.length < 10 || request[0] !== 0x05 || request[1] !== 0x01) {
          clientSocket.destroy()
          return
        }
        const atyp = request[3]
        let host = ''
        let portOffset = 0
        if (atyp === 0x01) {
          host = `${request[4]}.${request[5]}.${request[6]}.${request[7]}`
          portOffset = 8
        } else if (atyp === 0x03) {
          const len = request[4]
          host = request.subarray(5, 5 + len).toString('utf8')
          portOffset = 5 + len
        } else {
          clientSocket.destroy()
          return
        }
        const port = request.readUInt16BE(portOffset)
        const upstream = net.createConnection({ host, port }, () => {
          const reply = Buffer.from([0x05, 0x00, 0x00, 0x01, 127, 0, 0, 1, 0, 0])
          clientSocket.write(reply)
          clientSocket.pipe(upstream)
          upstream.pipe(clientSocket)
        })
        upstream.on('error', () => {
          clientSocket.write(Buffer.from([0x05, 0x05, 0x00, 0x01, 0, 0, 0, 0, 0, 0]))
          clientSocket.destroy()
        })
      })
    })
  })
  await new Promise<void>((resolve) => server.listen(0, '127.0.0.1', () => resolve()))
  return server
}

export const ensureLocalProxyEnv = async (): Promise<LocalProxyEnv> => {
  if (!localEnvPromise) {
    localEnvPromise = (async () => {
      const httpServer = await createLocalHttpTarget()
      const socksServer = await createLocalSocks5Server()
      const targetPort = (httpServer.address() as AddressInfo).port
      const socksPort = (socksServer.address() as AddressInfo).port
      return {
        targetPort,
        socksPort,
        close: async () => {
          await Promise.all([
            new Promise<void>((resolve) => httpServer.close(() => resolve())),
            new Promise<void>((resolve) => socksServer.close(() => resolve())),
          ])
        },
      }
    })()
  }
  return localEnvPromise
}
