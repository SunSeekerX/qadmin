import { request } from 'undici'

import { env } from '@/lib/env'
import type { HttpMethod } from '@/lib/types'

// 后端登录会解析 User-Agent(browser.version.split)，不带会 500；compare 等裸 fetch 路径复用此常量
export const BROWSER_UA = 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36'

// Node 24 native FormData + undici 8 request() 组合在 Go/Rust 后端会 hang（chunked 编码问题），
// 手动序列化 FormData 为 Buffer + boundary 确保 Content-Length 正确发送
const serializeFormData = async (form: FormData): Promise<{ body: Buffer; contentType: string }> => {
  const boundary = '----FormBoundary' + Math.random().toString(36).slice(2)
  const parts: Buffer[] = []
  for (const [name, value] of form.entries()) {
    let header = `--${boundary}\r\nContent-Disposition: form-data; name="${name}"`
    if (value instanceof Blob) {
      const filename = (value as any).name || 'blob'
      header += `; filename="${filename}"\r\nContent-Type: ${value.type || 'application/octet-stream'}`
      header += '\r\n\r\n'
      parts.push(Buffer.from(header))
      parts.push(Buffer.from(await value.arrayBuffer()))
    } else {
      header += '\r\n\r\n'
      parts.push(Buffer.from(header))
      parts.push(Buffer.from(String(value)))
    }
    parts.push(Buffer.from('\r\n'))
  }
  parts.push(Buffer.from(`--${boundary}--\r\n`))
  return { body: Buffer.concat(parts), contentType: `multipart/form-data; boundary=${boundary}` }
}

export interface RequestOptions {
  method: HttpMethod
  path: string
  query?: Record<string, any>
  body?: any
  rawBody?: any
  token?: string
  headers?: Record<string, string>
}

export interface HttpResponse {
  status: number
  headers: Record<string, string>
  data: any
}

export class HttpClient {
  private baseUrl: string
  private apiPrefix: string
  private tenantId: string

  constructor(baseUrl?: string, apiPrefix?: string, tenantId?: string) {
    this.baseUrl = baseUrl || env.BASE_URL
    this.apiPrefix = apiPrefix ?? env.API_PREFIX
    this.tenantId = tenantId ?? env.TENANT_ID
  }

  private buildUrl(path: string, query?: Record<string, any>): string {
    const base = `${this.baseUrl}${this.apiPrefix}${path}`
    if (!query) return base
    const params = new URLSearchParams()
    for (const [key, value] of Object.entries(query)) {
      if (value != null) params.set(key, String(value))
    }
    const qs = params.toString()
    return qs ? `${base}?${qs}` : base
  }

  async request(options: RequestOptions): Promise<HttpResponse> {
    const url = this.buildUrl(options.path, options.query)
    const headers: Record<string, string> = {
      // 后端登录接口会解析 User-Agent，undici 默认不带 UA 会导致 500，必须显式带
      'User-Agent': BROWSER_UA,
      // 多租户：登录(无 JWT)必须带；已登录请求带着也无害（与 JWT 租户一致）
      'tenant-id': this.tenantId,
      ...options.headers,
    }
    if (!('Content-Type' in headers) && options.rawBody === undefined) headers['Content-Type'] = 'application/json'
    if (options.token) headers['Authorization'] = `Bearer ${options.token}`

    // FormData 手动序列化避免 undici 8 + Node 24 chunked hang
    let body: any
    if (options.rawBody instanceof FormData) {
      const serialized = await serializeFormData(options.rawBody)
      body = serialized.body
      headers['Content-Type'] = serialized.contentType
    } else if (options.rawBody !== undefined) {
      body = options.rawBody
    } else if (options.body !== undefined) {
      body = JSON.stringify(options.body)
    }

    const res = await request(url, {
      method: options.method,
      headers,
      body,
    })

    const responseHeaders: Record<string, string> = {}
    for (const [key, value] of Object.entries(res.headers)) {
      if (typeof value === 'string') responseHeaders[key] = value
      else if (Array.isArray(value)) responseHeaders[key] = value[0]
    }

    let data: any
    const contentType = responseHeaders['content-type'] || ''
    if (contentType.includes('application/json')) data = await res.body.json()
    else data = await res.body.text()

    return { status: res.statusCode, headers: responseHeaders, data }
  }

  get(path: string, query?: Record<string, any>, token?: string) {
    return this.request({ method: 'GET', path, query, token })
  }
  post(path: string, body?: any, token?: string) {
    return this.request({ method: 'POST', path, body, token })
  }
  put(path: string, body?: any, token?: string) {
    return this.request({ method: 'PUT', path, body, token })
  }
  delete(path: string, token?: string) {
    return this.request({ method: 'DELETE', path, token })
  }
}

export const createClient = (baseUrl?: string, apiPrefix?: string, tenantId?: string): HttpClient =>
  new HttpClient(baseUrl, apiPrefix, tenantId)
