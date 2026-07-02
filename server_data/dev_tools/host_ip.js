const { execSync } = require('child_process')
const os = require('os')
const fs = require('fs')

const isWSL = () => {
  if (os.platform() !== 'linux') return false
  try {
    return fs.readFileSync('/proc/version', 'utf8').toLowerCase().includes('microsoft')
  } catch (e) {
    return false
  }
}

// 查询当前实际运行的 WSL 网络模式，命令成功就返回真实模式名(nat/mirrored/bridged/virtioproxy/none/...)，只有执行失败才返回 null
// 关键: 不做白名单过滤——除 mirrored/nat 外 WSL 还有 bridged/virtioproxy/none 等合法模式，白名单会把它们误判成"查询失败"
// stdio 第三位 ignore 掉 stderr，避免 wslinfo 的底层报错(如 Cannot open netlink socket)混进输出
const getNetworkingMode = () => {
  try {
    const cmd = os.platform() === 'win32' ? 'wsl wslinfo --networking-mode' : 'wslinfo --networking-mode'
    return execSync(cmd, { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] }).trim().toLowerCase() || null
  } catch (e) {
    return null
  }
}

const getDefaultGateway = () => {
  try {
    const gateway = execSync("ip route show default | awk '{print $3}'", { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] }).trim()
    return gateway || null
  } catch (e) {
    return null
  }
}

const getLocalIPs = () => {
  const interfaces = os.networkInterfaces()
  const ips = []
  Object.entries(interfaces).forEach(([name, addrs]) => {
    addrs.forEach((addr) => {
      if (addr.family === 'IPv4' && !addr.internal) ips.push({ name, address: addr.address })
    })
  })
  return ips
}

const mode = getNetworkingMode()

if (isWSL()) {
  // WSL 内: 告诉用户怎么访问 Windows 宿主机服务
  if (mode === 'mirrored') {
    console.log('镜像(mirrored)网络模式: WSL 内直接用 localhost 访问 Windows 服务')
  } else if (mode === 'nat') {
    const gateway = getDefaultGateway()
    console.log(gateway ? `NAT 网络模式: 宿主机(Windows) IP 为 ${gateway}` : 'NAT 网络模式: 未能获取默认网关(ip 不可用或无默认路由)，可手动执行 ip route show default')
  } else if (mode === 'none') {
    console.log('none 网络模式: WSL 已断开网络，无法访问 Windows 服务(参见 .wslconfig 文档)')
  } else if (mode) {
    // bridged / virtioproxy 等: 访问语义各异，只客观报模式名 + 网关，不猜访问方向
    const gateway = getDefaultGateway()
    console.log(`当前为 ${mode} 网络模式(本脚本只内置 mirrored/nat 的访问方式，其它模式各异)。默认网关 ${gateway || '未获取到'} 供参考，请查 WSL 网络文档确认`)
  } else {
    // 查询失败: 模式未知，不收窄成 mirrored/nat；列出全部模式的对照，让用户先确认模式再对号入座
    const gateway = getDefaultGateway()
    console.log('未能查询到网络模式(wslinfo 不可用或执行失败)，无法确定访问方式，请按你实际的网络模式对照:')
    console.log('  mirrored              -> 用 localhost 访问 Windows 服务')
    console.log(`  nat                   -> 用默认网关 ${gateway || '(未获取到，可手动执行 ip route show default)'}`)
    console.log('  bridged / virtioproxy -> 访问方式各异，查 WSL 网络文档')
    console.log('  none                  -> WSL 无网络，无法访问')
  }
} else if (mode === 'mirrored') {
  console.log('镜像(mirrored)网络模式: WSL 内直接用 localhost 访问本机服务')
} else if (mode === 'none') {
  console.log('none 网络模式: WSL 已断开网络，无法互访(参见 .wslconfig 文档)')
} else {
  // Windows 且非镜像(nat / bridged / virtioproxy / 查询失败): 列出本机地址供参考
  // 只有确定是 nat 才高亮 WSL 网卡；null 仅代表查询失败、模式未知，不能假设成 nat 去高亮无关网卡
  const markWsl = mode === 'nat'
  if (mode === null) {
    console.log('未能查询到网络模式(wsl wslinfo 不可用或执行失败)，无法确定 WSL 该连哪个地址。')
    console.log('下面列出本机全部 IPv4，请按你实际的网络模式对照(mirrored->localhost；nat->vEthernet (WSL) 网卡；bridged/virtioproxy->查文档；none->无网络):')
  } else if (mode !== 'nat') {
    console.log(`当前为 ${mode} 网络模式(本脚本只内置 mirrored/nat 的访问方式)，下方为本机各网卡地址供参考:`)
  }
  const ips = getLocalIPs()
  const wslAdapter = markWsl ? ips.find(({ name }) => /wsl/i.test(name)) : null
  console.log('本机 IP:')
  ips.forEach(({ name, address }) => {
    console.log(`  ${name}: ${address}${wslAdapter && wslAdapter.address === address ? '  <- WSL(NAT 模式)通过这个访问' : ''}`)
  })
  if (markWsl && !wslAdapter) console.log('未找到 vEthernet (WSL) 虚拟网卡，请确认 WSL 是否已启动')
}
