const { exec, execSync } = require('child_process')
const os = require('os')
const path = require('path')
require('dotenv').config({ path: path.join(__dirname, '..', '.env.development'), quiet: true, debug: false })

const port = process.argv[2] || process.env.SERVER_PORT

const killPort = (port) => {
  const platform = os.platform()

  console.log(`Checking port ${port} on ${platform}...`)

  if (platform === 'win32') {
    // Windows: 查找占用端口的进程并杀掉
    exec(`netstat -ano | findstr :${port} | findstr LISTENING`, { encoding: 'utf8' }, (err, stdout, stderr) => {
      if (err || !stdout) {
        console.log(`Port ${port} is not in use.`)
        process.exit(0)
        return
      }

      // 解析PID
      const lines = stdout.split('\n')
      const pids = new Set()

      lines.forEach((line) => {
        const parts = line.trim().split(/\s+/)
        const pid = parts[parts.length - 1]
        if (pid && !isNaN(pid) && pid !== '0') {
          pids.add(pid)
        }
      })

      if (pids.size === 0) {
        console.log(`Port ${port} is not in use.`)
        process.exit(0)
        return
      }

      // 杀掉进程
      let anySuccess = false
      pids.forEach((pid) => {
        console.log(`Killing process ${pid} using port ${port}...`)
        
        // 先获取进程信息
        try {
          const processInfo = execSync(`wmic process where ProcessId=${pid} get Name,ExecutablePath`, { encoding: 'utf8' })
          console.log(`Process info:`, processInfo.trim())
        } catch (e) {
          // 忽略错误
        }
        
        try {
          // 先尝试普通方式，使用 chcp 65001 设置 UTF-8 编码
          execSync(`chcp 65001 > nul && taskkill /PID ${pid} /F`, { 
            encoding: 'utf8',
            shell: 'cmd.exe'
          })
          console.log(`✓ Process ${pid} killed successfully.`)
          anySuccess = true
        } catch (err) {
          // 如果是权限问题，提供更详细的指导
          if (err.message.includes('Access is denied')) {
            console.error(`\n❌ Cannot kill process ${pid} - Access denied`)
            console.error(`\nOptions to fix this:`)
            console.error(`1. Run your terminal as Administrator`)
            console.error(`2. Or manually kill the process:`)
            console.error(`   - Open Task Manager (Ctrl+Shift+Esc)`)
            console.error(`   - Find the process with PID ${pid}`)
            console.error(`   - Right-click and choose "End Task"`)
            console.error(`3. Or run this command in admin terminal:`)
            console.error(`   taskkill /PID ${pid} /F\n`)
            
            // 尝试至少关闭连接
            try {
              execSync(`netsh int ipv4 delete excludedportrange protocol=tcp startport=${port} numberofports=1`, { 
                encoding: 'utf8',
                stdio: 'ignore'
              })
            } catch (e) {
              // 忽略错误
            }
          } else {
            console.error(`Failed to kill process ${pid}:`, err.message)
          }
        }
      })
      
      if (!anySuccess && pids.size > 0) {
        console.error(`\n⚠️  Port ${port} is still in use. The dev server may fail to start.`)
        console.error(`Please kill the process manually or run terminal as administrator.\n`)
      }

      // 等待一下让进程被杀掉
      setTimeout(() => {
        console.log(`Port ${port} should be free now.`)
        process.exit(0)
      }, 1000)
    })
  } else {
    // Linux/Mac: 使用 lsof 或 fuser
    exec(`lsof -ti:${port}`, (err, stdout, stderr) => {
      if (err || !stdout) {
        console.log(`Port ${port} is not in use.`)
        process.exit(0)
        return
      }

      const pid = stdout.trim()
      console.log(`Killing process ${pid} using port ${port}...`)

      exec(`kill -9 ${pid}`, (killErr, killStdout, killStderr) => {
        if (killErr) {
          console.error(`Failed to kill process ${pid}:`, killErr.message)
        } else {
          console.log(`Process ${pid} killed successfully.`)
        }
        process.exit(0)
      })
    })
  }
}

killPort(port)
