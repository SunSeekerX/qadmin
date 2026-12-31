import assert from 'node:assert/strict'
import { test } from 'node:test'

import { buildNavCategoryDeleteConfirm } from '../src/admin/views/biz/nav/nav_delete_confirm.js'

test('inline single category delete confirm names category and warns about cascading website deletion', () => {
  const text = buildNavCategoryDeleteConfirm({ id: 12, name: '开发文档' })
  assert.match(text, /开发文档/)
  assert.match(text, /#12/)
  assert.match(text, /连带删除该分类下的全部网站/)
})

test('batch category delete confirm states selected count, names, and cascading website deletion', () => {
  const twoText = buildNavCategoryDeleteConfirm([
    { id: 1, name: '开发文档' },
    { id: 2, name: '设计资源' },
  ])
  assert.match(twoText, /已选的 2 个导航分类/)
  assert.match(twoText, /开发文档/)
  assert.match(twoText, /设计资源/)
  assert.match(twoText, /连带删除这些分类下的全部网站/)

  const manyText = buildNavCategoryDeleteConfirm([
    { id: 1, name: '分类一' },
    { id: 2, name: '分类二' },
    { id: 3, name: '分类三' },
    { id: 4, name: '分类四' },
  ])
  assert.match(manyText, /已选的 4 个导航分类/)
  assert.match(manyText, /等共 4 个分类/)
  assert.match(manyText, /连带删除这些分类下的全部网站/)
})
