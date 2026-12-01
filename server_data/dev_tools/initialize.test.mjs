import test from 'node:test'
import assert from 'node:assert/strict'
import { EventEmitter } from 'node:events'
import { initialize, initializationTasks } from './initialize.mjs'

test('setup/reset 同时初始化独立数据库，容器非零退出不能报告成功', async () => {
  assert.deepEqual(initializationTasks('setup'), [['mysqlc'], ['chc']])
  assert.deepEqual(initializationTasks('reset'), [['mysqlc'], ['chc', 'reset'], ['redisc']])
  assert.throws(() => initializationTasks('unknown'))
  for (const fail of [false, true]) {
    const calls = []
    const execute = (command, args) => {
      calls.push(args)
      const child = new EventEmitter()
      child.stdout = new EventEmitter()
      queueMicrotask(() => {
        if (args[0] === 'wait') child.stdout.emit('data', fail && args[1].includes('mysqlc') ? '9\n' : '0\n')
        child.emit('close', 0)
      })
      return child
    }
    if (fail) await assert.rejects(initialize('reset', execute), /mysqlc 失败/)
    else await initialize('reset', execute)
    const starts = calls.filter(args => args.includes('run'))
    assert.equal(starts.length, 3)
    assert.equal(calls.filter(args => args[0] === 'rm').length, 3)
    assert.ok(calls.indexOf(starts.at(-1)) < calls.findIndex(args => args[0] === 'wait'))
  }
})
