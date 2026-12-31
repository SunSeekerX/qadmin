package com.qadmin.security

import com.auth0.jwt.JWT
import com.auth0.jwt.algorithms.Algorithm
import com.auth0.jwt.interfaces.DecodedJWT
import com.qadmin.config.AppProps
import org.springframework.stereotype.Component
import java.util.Date

// JWT 签发与校验（HS256），claims 对齐 NestJS Payload: userId/pv/sid/tenantId。
@Component
class JwtService(private val appProps: AppProps) {
    private val algorithm = Algorithm.HMAC256(appProps.jwtSecret)
    private val verifier = JWT.require(algorithm).build()

    fun sign(userId: Int, pv: Int, sid: String, tenantId: Int): String {
        val now = System.currentTimeMillis() / 1000
        return JWT.create()
            .withClaim("userId", userId)
            .withClaim("pv", pv)
            .withClaim("sid", sid)
            .withClaim("tenantId", tenantId)
            .withClaim("sat", now)
            .withClaim("idle", appProps.sessionIdleSeconds)
            .withIssuedAt(Date(now * 1000))
            .withExpiresAt(Date((now + appProps.sessionMaxSeconds) * 1000))
            .sign(algorithm)
    }

    fun verify(token: String): DecodedJWT = verifier.verify(token)
}
