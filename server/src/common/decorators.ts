import { SetMetadata, createParamDecorator, ExecutionContext, applyDecorators, Type } from '@nestjs/common'
import { ApiExtraModels, ApiOkResponse, getSchemaPath } from '@nestjs/swagger'

import * as constants from './constants'
import { LogicalEnum } from './types'
import { PaginatedDto } from './base_dto'

// ========== Public ==========

// 设置不进行 jwt 校验
export const Public = () => SetMetadata(constants.PUBLIC_KEY, true)

// ========== Keep ==========

export const Keep = () => SetMetadata(constants.KEEP_KEY, true)

// ========== TenantIgnore ==========

// 标记忽略租户校验的 Controller/接口（租户表本身、登录前公开接口等）
export const TenantIgnore = () => SetMetadata(constants.TENANT_IGNORE_KEY, true)

// ========== RequiresPermissions ==========

export type PermissionObj = {
  permissionArr: string[]
  logical: LogicalEnum
}

export const RequiresPermissions = (permissions: string | string[], logical: LogicalEnum = LogicalEnum.or) => {
  let permissionObj: PermissionObj = {
    permissionArr: [],
    logical,
  }
  if (typeof permissions === 'string') {
    permissionObj = {
      permissionArr: [permissions],
      logical,
    }
  } else if (permissions instanceof Array) {
    permissionObj = {
      permissionArr: permissions,
      logical,
    }
  }
  return SetMetadata(constants.PERMISSION_KEY_METADATA, permissionObj)
}

// ========== RequiresRoles ==========

export type RoleObj = {
  roleArr: string[]
  logical: LogicalEnum
}

export const RequiresRoles = (roles: string | string[], logical: LogicalEnum = LogicalEnum.or) => {
  let roleObj: RoleObj = {
    roleArr: [],
    logical,
  }
  if (typeof roles === 'string') {
    roleObj = {
      roleArr: [roles],
      logical,
    }
  } else if (roles instanceof Array) {
    roleObj = {
      roleArr: roles,
      logical,
    }
  }
  return SetMetadata(constants.ROLES_KEY_METADATA, roleObj)
}

// ========== DataScope ==========

export class DeptOrUserAlias {
  deptAlias?: string = 'dept'
  userAlias?: string = 'user'
}
export const DataScope = (deptOrUserAlias?: DeptOrUserAlias) => {
  const aliaObj = Object.assign(new DeptOrUserAlias(), deptOrUserAlias)
  return SetMetadata(constants.DATASCOPE_KEY_METADATA, aliaObj)
}

// ========== DataScopeSql ==========

export const DataScopeSql = createParamDecorator((data: unknown, ctx: ExecutionContext) => {
  const request = ctx.switchToHttp().getRequest()
  return request.dataScope
})

// ========== Log ==========

export enum BusinessTypeEnum {
  /* 其他 */
  other = '1',

  /* 插入 */
  insert = '2',

  /* 更新 */
  update = '3',

  /* 删除 */
  delete = '4',

  /* 授权 */
  grant = '5',

  /* 导出 */
  export = '6',

  /* 导入 */
  import = '7',

  /* 强退 */
  force = '8',

  /* 清除 */
  clean = '9',
}

export class LogOption {
  /* 操作模块 */
  title: string

  /* 操作功能 */
  businessType?: BusinessTypeEnum = BusinessTypeEnum.other

  /* 是否保存请求的参数 */
  isSaveRequestData?: boolean = true

  /* 是否保存响应的参数 */
  isSaveResponseData?: boolean = true
}

export const Log = (logOption: LogOption) => {
  const option = Object.assign(new LogOption(), logOption)
  return SetMetadata(constants.LOG_KEY_METADATA, option)
}

// ========== RepeatSubmit ==========

export class RepeatSubmitOption {
  interval?: number = 5 //默认5s
  message?: string = '请求过于频繁'
}

export const RepeatSubmit = (option?: RepeatSubmitOption) => {
  const repeatSubmitOption = Object.assign(new RepeatSubmitOption(), option)
  return SetMetadata(constants.REOEATSUBMIT_METADATA, repeatSubmitOption)
}

// ========== User ==========

export enum UserEnum {
  'userId' = 'userId',
  'userName' = 'userName',
  'nickName' = 'nickName',
  'deptId' = 'deptId',
  'deptName' = 'deptName',
}

// 设置在参数中 获取 哪些用户信息
export const User = createParamDecorator((data: UserEnum, ctx: ExecutionContext) => {
  const request = ctx.switchToHttp().getRequest()
  const user = request.user
  return data ? user && user.userId : user
})

// ========== ApiDataResponse ==========

export enum typeEnum {
  'string' = 'string',
  'number' = 'number',
  'boolean' = 'boolean',
  'object' = 'object',
  'stringArr' = 'stringArr',
  'numberArr' = 'numberArr',
  'booleanArr' = 'booleanArr',
  'objectArr' = 'objectArr',
}

export const ApiDataResponse = <TModel extends Type<any>>(type: typeEnum, model?: TModel) => {
  const applyDecoratorArr = []
  let data: Object

  switch (type) {
    case typeEnum.string:
    case typeEnum.number:
    case typeEnum.boolean:
      data = {
        type: type,
      }
      break
    case typeEnum.stringArr:
    case typeEnum.numberArr:
    case typeEnum.booleanArr:
      data = {
        type: 'array',
        items: {
          type: type.slice(0, -3),
        },
      }
      break
    case typeEnum.object:
      if (!model) throw Error('返回值为typeEnum.object时请填写类型！')
      applyDecoratorArr.push(ApiExtraModels(model))
      data = {
        $ref: getSchemaPath(model),
      }
      break
    case typeEnum.objectArr:
      if (!model) throw Error('返回值为typeEnum.objectArr时请填写类型！')
      applyDecoratorArr.push(ApiExtraModels(model))
      data = {
        type: 'array',
        items: { $ref: getSchemaPath(model) },
      }
    default:
      break
  }
  applyDecoratorArr.push(
    ApiOkResponse({
      schema: {
        allOf: [
          {
            properties: {
              data: data,
            },
          },
        ],
      },
    }),
  )
  return applyDecorators(...applyDecoratorArr)
}

// ========== ApiPaginatedResponse ==========

export const ApiPaginatedResponse = <TModel extends Type<any>>(model: TModel) => {
  return applyDecorators(
    ApiExtraModels(PaginatedDto),
    ApiExtraModels(model),
    ApiOkResponse({
      schema: {
        title: `PaginatedResponseOf${model.name}`,
        allOf: [
          { $ref: getSchemaPath(PaginatedDto) },
          {
            properties: {
              rows: {
                type: 'array',
                items: { $ref: getSchemaPath(model) },
              },
            },
          },
        ],
      },
    }),
  )
}
