export const runtimeLabel = (value) => ({ browser: '浏览器', nest: 'NestJS', nestjs: 'NestJS', go: 'Go', rust: 'Rust' })[value] ?? value
export const httpStatusClass = (value) => value >= 500 ? 'monitor-danger' : value >= 400 ? 'monitor-warning' : ''
export const httpStatusLabel = (value) => value > 0 ? `HTTP ${value}` : '未记录 HTTP'
