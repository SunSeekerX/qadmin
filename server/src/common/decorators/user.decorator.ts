import { createParamDecorator, ExecutionContext } from '@nestjs/common'

// 取当前登录用户字段的枚举(配合 UserInfoPipe：userId 直接用 token 值，其余从 redis 反查)
export enum UserEnum {
  userId = 'userId',
  userName = 'userName',
  nickName = 'nickName',
  deptId = 'deptId',
  deptName = 'deptName',
}

// 参数装饰器：@User(UserEnum.userId) 取 request.user 上对应字段，无参时取整个 user
export const User = createParamDecorator((data: UserEnum, ctx: ExecutionContext) => {
  const request = ctx.switchToHttp().getRequest()
  const user = request.user
  return data ? user?.[data] : user
})
