import useUserStore from '@/admin/store/modules/user.js'

/**
 * 字符权限校验
 * @param {Array} value 校验值
 * @returns {Boolean}
 */
export function checkPermi(value) {
  if (value && value instanceof Array && value.length > 0) {
    const permissions = useUserStore().permissions
    const permissionDatas = value
    const all_permission = '*:*:*'

    const hasPermission = permissions.some((permission) => {
      return all_permission === permission || permissionDatas.includes(permission)
    })

    if (!hasPermission) {
      return false
    }
    return true
  } else {
    console.error(`need roles! Like checkPermi="['system:user:add','system:user:edit']"`)
    return false
  }
}

/**
 * 角色权限校验
 * @param {Array} value 校验值
 * @returns {Boolean}
 */
export function checkRole(value) {
  if (value && value instanceof Array && value.length > 0) {
    const roles = useUserStore().roles
    const permissionRoles = value
    const super_admin = 'admin'

    const hasRole = roles.some((role) => {
      return super_admin === role || permissionRoles.includes(role)
    })

    if (!hasRole) {
      return false
    }
    return true
  } else {
    console.error(`need roles! Like checkRole="['admin','editor']"`)
    return false
  }
}

// 函数式权限校验（对齐 llysc：模板用 v-if 调用，替代已移除的 v-hasPermi/v-hasRole 指令）
// 单个权限
export const hasPermi = (permission) => checkPermi([permission])
// 任一权限（OR）—— 等价旧 v-hasPermi="[...]"
export const hasPermiOr = (permissions) => checkPermi(permissions)
// 全部权限（AND）
export const hasPermiAnd = (permissions) => permissions.every((p) => checkPermi([p]))
// 单个角色
export const hasRole = (role) => checkRole([role])
// 任一角色（OR）—— 等价旧 v-hasRole="[...]"
export const hasRoleOr = (roles) => checkRole(roles)
// 全部角色（AND）
export const hasRoleAnd = (roles) => roles.every((r) => checkRole([r]))
