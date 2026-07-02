package com.qadmin.security

import com.auth0.jwt.JWT
import com.auth0.jwt.algorithms.Algorithm
import com.auth0.jwt.interfaces.DecodedJWT
import com.qadmin.config.AppProps
import org.springframework.stereotype.Component
import java.util.Date

// JWT 签发与校验（HS256），claims 对齐 NestJS Payload: userId/pv/sid/tenantId。
// 签发过期 168h，但实际生命周期由 Redis token TTL 控制（状态化 JWT，每请求查 Redis）。
@Component
class JwtService(appProps: AppProps) {
    private val algorithm = Algorithm.HMAC256(appProps.jwtSecret)
    private val verifier = JWT.require(algorithm).build()
    private val signExpiresMs = 168L * 3600 * 1000

    fun sign(userId: Int, pv: Int, sid: String, tenantId: Int): String =
        JWT.create()
            .withClaim("userId", userId)
            .withClaim("pv", pv)
            .withClaim("sid", sid)
            .withClaim("tenantId", tenantId)
            .withExpiresAt(Date(System.currentTimeMillis() + signExpiresMs))
            .sign(algorithm)

    fun verify(token: String): DecodedJWT = verifier.verify(token)
}
