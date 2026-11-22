#!/usr/bin/env node

import { execFileSync } from 'node:child_process'
import crypto from 'node:crypto'
import { fileURLToPath } from 'node:url'

const frontendRoot = fileURLToPath(new URL('../', import.meta.url))

const getGitHash = () => {
  try {
    return execFileSync('git', ['rev-parse', '--short', 'HEAD'], { cwd: frontendRoot, stdio: 'pipe' }).toString().trim()
  } catch {
    return null
  }
}

const generateRandomHash = () => crypto.randomBytes(4).toString('hex').slice(0, 7)

const hash = getGitHash() || generateRandomHash()
console.log(hash)
