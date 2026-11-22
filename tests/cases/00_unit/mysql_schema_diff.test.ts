import { readFileSync } from 'node:fs'
import { describe, it, expect } from 'vitest'
import { diffMysqlSchema } from '../../../server/src/modules/monitor/mysql_schema_diff'

const fixture = JSON.parse(readFileSync(new URL('../../fixtures/mysql_schema_diff.json', import.meta.url), 'utf8'))
const baseline = JSON.parse(readFileSync(new URL('../../fixtures/mysql_schema_baseline.json', import.meta.url), 'utf8'))

describe('init.sql shared schema contract (offline)', () => {
  it('matches the Go/Rust fixture including safe and destructive changes', () => {
    expect(diffMysqlSchema(fixture.database, baseline, fixture.tables, fixture.columns, fixture.indexes)).toEqual(fixture.expected)
  })
})
