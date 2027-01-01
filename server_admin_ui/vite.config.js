import { fileURLToPath, URL } from 'node:url'
import path from 'node:path'
import fs from 'node:fs'

import { defineConfig, loadEnv } from 'vite'

import vue from '@vitejs/plugin-vue'
import AutoImport from 'unplugin-auto-import/vite'
import UnoCSS from 'unocss/vite'
import { createSvgIconsPlugin } from 'vite-plugin-svg-icons'
import setupExtend from 'unplugin-vue-setup-extend-plus/vite'
import compression from 'vite-plugin-compression'
import { privateSourceMapsPlugin } from './scripts/private_sourcemaps.js'
import { nodePolyfills } from 'vite-plugin-node-polyfills'

const frontendRoot = fileURLToPath(new URL('./', import.meta.url))

function registerPageFallback(server) {
  server.middlewares.use((req, res, next) => {
    const pathname = (req.url || '').split('?')[0]
    if (!req.headers.accept?.includes('text/html')) return next()
    if (/^\/(?:dev-api|api(?:-[^/]+)?|ws(?:-[^/]+)?|upload|swagger-ui|src|node_modules)(?:\/|$)/.test(pathname)) return next()
    if (pathname.startsWith('/@') || pathname.includes('.')) return next()
    req.url = /^\/admin(\/|$)/.test(pathname) ? '/admin.html' : '/index.html'
    next()
  })
}

function preloadIconsPlugin(rootDir) {
  const virtualId = 'virtual:preload-icons'
  const resolvedVirtualId = `\0${virtualId}`
  const iconRe = /\b(lucide|tabler):([a-z0-9-]+)\b/g

  const scanDir = (dir, exts, out) => {
    if (!fs.existsSync(dir)) return
    for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
      if (entry.name === 'node_modules' || entry.name === 'dist' || entry.name.startsWith('.')) continue
      const full = path.join(dir, entry.name)
      if (entry.isDirectory()) {
        scanDir(full, exts, out)
      } else if (exts.some((ext) => entry.name.endsWith(ext))) {
        const text = fs.readFileSync(full, 'utf-8')
        let match
        while ((match = iconRe.exec(text)) !== null) {
          out[match[1]].add(match[2])
        }
      }
    }
  }

  return {
    name: 'preload-icons',
    resolveId(id) {
      if (id === virtualId) return resolvedVirtualId
    },
    load(id) {
      if (id !== resolvedVirtualId) return null
      const used = { lucide: new Set(), tabler: new Set() }
      scanDir(path.join(rootDir, 'src'), ['.vue', '.js', '.ts'], used)
      scanDir(path.resolve(rootDir, '../server_data'), ['.sql'], used)

      const collections = []
      for (const prefix of ['lucide', 'tabler']) {
        const names = used[prefix]
        if (!names.size) continue
        const jsonPath = path.join(rootDir, 'node_modules', `@iconify-json/${prefix}`, 'icons.json')
        if (!fs.existsSync(jsonPath)) continue
        const raw = JSON.parse(fs.readFileSync(jsonPath, 'utf-8'))
        const icons = {}
        const aliases = {}
        const addIconByName = (name) => {
          if (raw.icons?.[name]) {
            icons[name] = raw.icons[name]
          } else if (raw.aliases?.[name]) {
            aliases[name] = raw.aliases[name]
            const parent = raw.aliases[name].parent
            if (parent && raw.icons?.[parent]) icons[parent] = raw.icons[parent]
          }
        }
        for (const name of names) addIconByName(name)
        const col = { prefix, width: raw.width, height: raw.height, icons }
        if (Object.keys(aliases).length) col.aliases = aliases
        collections.push(col)
      }
      return `export const PRELOAD_ICON_COLLECTIONS = ${JSON.stringify(collections)};\n`
    },
  }
}

// https://vitejs.dev/config/
export default defineConfig(({ mode, command }) => {
  const env = loadEnv(mode, frontendRoot)
  const pkg = JSON.parse(fs.readFileSync(path.resolve(frontendRoot, 'package.json'), 'utf-8'))
  const isBuild = command.includes('build')
  const isProduction = mode === 'production'
  const { VITE_APP_ENV, VITE_BUILD_COMPRESS } = env

  // 构建时间只算一次，define 与 build-info.txt 共用
  const bizTz = env.VITE_BIZ_TIMEZONE || 'Asia/Shanghai'
  const buildTime = new Date().toLocaleString('sv-SE', { timeZone: bizTz }).slice(0, 19)
  const buildInfoText = () => {
    const buildHash = process.env.VITE_BUILD_HASH || 'N/A'
    return `Version: ${pkg.version}\nBuild Time: ${buildTime}\nBuild Hash: ${buildHash}`
  }

  const plugins = [
    ...(isProduction ? [privateSourceMapsPlugin({ release: process.env.VITE_BUILD_HASH || pkg.version })] : []),
    preloadIconsPlugin(frontendRoot),
    nodePolyfills({
      globals: {
        global: true,
        process: true,
        Buffer: true,
      },
    }),
    UnoCSS({ configFile: path.resolve(frontendRoot, 'uno.config.ts') }),
    vue(),
    AutoImport({
      include: [/\.[tj]sx?$/, /\.vue$/, /\.vue\?vue/, /\.md$/],
      imports: ['vue', 'vue-router', 'pinia'],
      defaultExportByFilename: false,
      dirs: [],
      dts: isBuild ? false : path.resolve(frontendRoot, 'src/auto-imports.d.ts'),
      eslintrc: {
        enabled: !isBuild,
        filepath: path.resolve(frontendRoot, '.eslintrc-auto-import.json'),
        globalsPropValue: true,
      },
    }),
    setupExtend({}),
    createSvgIconsPlugin({
      iconDirs: [path.resolve(frontendRoot, 'src/admin/components/SvgIcon/svg')],
      symbolId: 'icon-[dir]-[name]',
      svgoOptions: command === 'build',
    }),
    // 生成 /build-info.txt 供 dashboard 显示构建时间/hash
    // 缺这个文件时请求会被 SPA history 兜底成 index.html，dashboard 就会把 <!doctype html> 当成构建信息显示
    {
      name: 'build-info-dev',
      apply: 'serve',
      configureServer(server) {
        server.middlewares.use((req, res, next) => {
          if (req.url.split('?')[0] === '/build-info.txt') {
            res.setHeader('Content-Type', 'text/plain')
            res.end(buildInfoText())
          } else {
            next()
          }
        })
      },
    },
    {
      name: 'build-info-emit',
      apply: 'build',
      generateBundle() {
        this.emitFile({ type: 'asset', fileName: 'build-info.txt', source: buildInfoText() })
      },
    },
    {
      // dev 与手动快照共用多入口路由，API、上传目录和 Swagger 交给原有代理。
      name: 'mpa-dev-fallback',
      apply: 'serve',
      configureServer: registerPageFallback,
      configurePreviewServer: registerPageFallback,
    },
  ]
  if (isBuild && VITE_BUILD_COMPRESS) {
    const compressList = VITE_BUILD_COMPRESS.split(',')
    if (compressList.includes('gzip')) {
      plugins.push(
        compression({
          ext: '.gz',
          // 跳过 .map(会被 privateSourceMapsPlugin 移出并删除),避免白压缩再删
          filter: /\.(js|mjs|json|css|html|svg)$/i,
          deleteOriginFile: false,
        }),
      )
    }
    if (compressList.includes('brotli')) {
      plugins.push(
        compression({
          ext: '.br',
          algorithm: 'brotliCompress',
          filter: /\.(js|mjs|json|css|html|svg)$/i,
          deleteOriginFile: false,
        }),
      )
    }
  }
  /** @type {import('vite').UserConfig} */
  const config = {
    root: frontendRoot,
    envDir: frontendRoot,
    publicDir: path.resolve(frontendRoot, 'public'),
    build: {
      target: 'es2020',
      chunkSizeWarningLimit: 5000, // 单位是 kB
      // 用 esbuild 压缩 CSS：rolldown-vite 默认的 lightningcss 会对 RuoYi 的 :export 变量导出块报警告
      cssMinify: 'esbuild',
      sourcemap: isProduction ? 'hidden' : true,
      rollupOptions: {
        // 多入口: admin.html(管理后台) + index.html(对外业务)
        input: {
          admin: fileURLToPath(new URL('./admin.html', import.meta.url)),
          client: fileURLToPath(new URL('./index.html', import.meta.url)),
        },
        onwarn(warning, warn) {
          // 第三方依赖的良性告警(polyfill 直接 eval / 误置的 #__PURE__ 注释)，非本项目代码，忽略
          const loc = warning.id || warning.message || ''
          if ((warning.code === 'EVAL' || warning.code === 'INVALID_ANNOTATION') && loc.includes('node_modules')) {
            return
          }
          warn(warning)
        },
        output: {
          manualChunks(id) {
            if (id.includes('node_modules/echarts')) return 'echarts'
          },
        },
      },
      commonjsOptions: {
        transformMixedEsModules: true,
      },
    },
    optimizeDeps: {
      rolldownOptions: {
        transform: {
          define: {
            global: 'globalThis',
          },
        },
      },
    },
    // 部署生产环境和开发环境下的URL。
    // 默认情况下，vite 会假设你的应用是被部署在一个域名的根路径上
    base: VITE_APP_ENV === 'production' ? '/' : '/',
    // 注入到客户端：version_check.js 据此对比远端 build-info.txt 提示更新
    // VITE_BUILD_HASH 由 scripts/build.js 注入 process.env，dev 下为空(只显示版本号不检测)
    define: {
      'import.meta.env.VITE_BUILD_HASH': JSON.stringify(process.env.VITE_BUILD_HASH || ''),
      'import.meta.env.VITE_APP_VERSION': JSON.stringify(pkg.version || ''),
      'import.meta.env.VITE_BUILD_TIME': JSON.stringify(buildTime),
    },
    plugins,
    resolve: {
      // https://cn.vitejs.dev/config/#resolve-alias
      alias: {
        '~': fileURLToPath(new URL('./', import.meta.url)),
        '@': fileURLToPath(new URL('./src', import.meta.url)),
        'vue-i18n': 'vue-i18n/dist/vue-i18n.cjs.js',
        process: 'process/browser',
        crypto: 'crypto-browserify',
        stream: 'stream-browserify',
        zlib: 'browserify-zlib',
        util: 'rollup-plugin-node-polyfills/polyfills/util',
        sys: 'util',
        events: 'rollup-plugin-node-polyfills/polyfills/events',
        path: 'rollup-plugin-node-polyfills/polyfills/path',
        querystring: 'rollup-plugin-node-polyfills/polyfills/qs',
        url: 'rollup-plugin-node-polyfills/polyfills/url',
        http: 'rollup-plugin-node-polyfills/polyfills/http',
        https: 'rollup-plugin-node-polyfills/polyfills/http',
        os: 'rollup-plugin-node-polyfills/polyfills/os',
        assert: 'rollup-plugin-node-polyfills/polyfills/assert',
        constants: 'rollup-plugin-node-polyfills/polyfills/constants',
        _stream_duplex: 'rollup-plugin-node-polyfills/polyfills/readable-stream/duplex',
        _stream_passthrough: 'rollup-plugin-node-polyfills/polyfills/readable-stream/passthrough',
        _stream_readable: 'rollup-plugin-node-polyfills/polyfills/readable-stream/readable',
        _stream_writable: 'rollup-plugin-node-polyfills/polyfills/readable-stream/writable',
        _stream_transform: 'rollup-plugin-node-polyfills/polyfills/readable-stream/transform',
        timers: 'rollup-plugin-node-polyfills/polyfills/timers',
        console: 'rollup-plugin-node-polyfills/polyfills/console',
        vm: 'rollup-plugin-node-polyfills/polyfills/vm',
        tty: 'rollup-plugin-node-polyfills/polyfills/tty',
        domain: 'rollup-plugin-node-polyfills/polyfills/domain',
      },
      // https://cn.vitejs.dev/config/#resolve-extensions
      extensions: ['.mjs', '.js', '.ts', '.jsx', '.tsx', '.json', '.vue'],
    },
    // vite 相关配置
    server: {
      port: 80,
      host: true,
      open: false,
      ...(process.env.VITE_DISABLE_HMR === '1' ? { hmr: false } : {}),
      proxy: {
        '/dev-api/monitor/frontend/events': { target: 'http://localhost:3000/api', changeOrigin: false, rewrite: p => p.replace(/^\/dev-api/, '') },
        '/api-go/monitor/frontend/events': { target: 'http://localhost:9721', changeOrigin: false },
        '/api-rust/monitor/frontend/events': { target: 'http://localhost:9811', changeOrigin: false },
        '/api-php/monitor/frontend/events': { target: 'http://localhost:9911', changeOrigin: false },
        '/api-py/monitor/frontend/events': { target: 'http://localhost:9511', changeOrigin: false },
        '/api-java/monitor/frontend/events': { target: 'http://localhost:9411', changeOrigin: false },
        '/api-kotlin/monitor/frontend/events': { target: 'http://localhost:9311', changeOrigin: false },
        '/api-cs/monitor/frontend/events': { target: 'http://localhost:9611', changeOrigin: false },
        '/api-ruby/monitor/frontend/events': { target: 'http://localhost:10011', changeOrigin: false },
        '/api-swift/monitor/frontend/events': { target: 'http://localhost:10111', changeOrigin: false },
        '/api-cpp/monitor/frontend/events': { target: 'http://localhost:10211', changeOrigin: false },
        '/api-c/monitor/frontend/events': { target: 'http://localhost:10311', changeOrigin: false },
        // https://cn.vitejs.dev/config/#server-proxy
        '/dev-api': {
          target: 'http://localhost:3000/api',
          changeOrigin: true,
          rewrite: (p) => p.replace(/^\/dev-api/, ''),
        },
        // 多后端切换(BackendSwitcher / client 控件坞)开发代理：各后端在各自前缀下提供服务，不做 rewrite
        // 端口与 BACKEND_OPTIONS 一一对应，生产侧同名前缀见 nginx.conf.example
        // Kotlin 9311 / Java 9411 / Py 9511 / C# 9611 / Go 9721 / Rust 9811 / PHP 9911 / Ruby 10011 / Swift 10111 / C++ 10211 / C 10311
        // Go 用 9721 不是 9711：同源项目 llysc 的 server_go 占着 9711 且前缀同为 /api-go，
        // 撞端口时这里会静默把请求代理到 llysc 的后端上（比启动失败难查得多）
        '/api-go': { target: 'http://localhost:9721', changeOrigin: true },
        '/api-rust': { target: 'http://localhost:9811', changeOrigin: true },
        '/api-php': { target: 'http://localhost:9911', changeOrigin: true },
        '/api-py': { target: 'http://localhost:9511', changeOrigin: true },
        '/api-java': { target: 'http://localhost:9411', changeOrigin: true },
        '/api-kotlin': { target: 'http://localhost:9311', changeOrigin: true },
        '/api-cs': { target: 'http://localhost:9611', changeOrigin: true },
        '/api-ruby': { target: 'http://localhost:10011', changeOrigin: true },
        '/api-swift': { target: 'http://localhost:10111', changeOrigin: true },
        '/api-cpp': { target: 'http://localhost:10211', changeOrigin: true },
        // C 端的 /api-c 是 /api-cs 与 /api-cpp 的字符串前缀，用正则 key 锚定后必须紧跟 / 或串尾，
        // 否则前缀匹配会把 C# 与 C++ 的请求一起吞到 10311
        '^/api-c(?=/|$)': { target: 'http://localhost:10311', changeOrigin: true },
        '/upload': {
          target: 'http://localhost:3000',
          changeOrigin: true,
        },
        // NestJS Swagger UI 代理（挂在服务根 /swagger-ui，非 API 前缀下）
        // PHP swagger 走 /api-php 代理；Kotlin/C# swagger 走上面的去前缀代理条目
        '/swagger-ui': {
          target: 'http://localhost:3000',
          changeOrigin: true,
        },
        // 原生 WebSocket 代理（各后端 ws 挂在服务根 /ws，前端用 /ws-<id> 路由到对应后端）
        '/ws-go': { target: 'ws://localhost:9721', ws: true, changeOrigin: true, rewrite: (p) => p.replace(/^\/ws-go/, '/ws') },
        '/ws-rust': { target: 'ws://localhost:9811', ws: true, changeOrigin: true, rewrite: (p) => p.replace(/^\/ws-rust/, '/ws') },
        '/ws-kotlin': { target: 'ws://localhost:9311', ws: true, changeOrigin: true, rewrite: (p) => p.replace(/^\/ws-kotlin/, '/ws') },
        '/ws-cs': { target: 'ws://localhost:9611', ws: true, changeOrigin: true, rewrite: (p) => p.replace(/^\/ws-cs/, '/ws') },
        '/ws': {
          target: 'ws://localhost:3000',
          ws: true,
          changeOrigin: true,
        },
      },
    },
    //fix:error:stdin>:7356:1: warning: "@charset" must be the first rule in the file
    css: {
      preprocessorOptions: {
        scss: {
          api: 'modern-compiler', // or 'modern'
        },
      },
    },
  }

  if (isProduction) {
    config.esbuild = {
      drop: ['console', 'debugger'],
    }
  }

  return config
})
