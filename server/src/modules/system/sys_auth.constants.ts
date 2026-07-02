import { env } from 'src/common/env'

export const jwtConstants = {
  secret: env.jwtSecret,
}
