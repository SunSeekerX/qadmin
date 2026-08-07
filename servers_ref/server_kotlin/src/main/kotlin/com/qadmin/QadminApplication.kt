package com.qadmin

import com.qadmin.common.TimeUtil
import com.qadmin.config.AppProps
import org.mybatis.spring.annotation.MapperScan
import org.springframework.boot.ApplicationArguments
import org.springframework.boot.ApplicationRunner
import org.springframework.boot.autoconfigure.SpringBootApplication
import org.springframework.boot.context.properties.ConfigurationPropertiesScan
import org.springframework.boot.runApplication
import org.springframework.core.env.Environment
import org.springframework.scheduling.annotation.EnableScheduling
import org.springframework.stereotype.Component
import java.net.Inet4Address
import java.net.NetworkInterface
import java.time.LocalDateTime
import java.time.format.DateTimeFormatter

private const val ESC = "\u001b"

@SpringBootApplication
@EnableScheduling
@ConfigurationPropertiesScan("com.qadmin.config")
@MapperScan(basePackages = ["com.qadmin.modules"], annotationClass = org.apache.ibatis.annotations.Mapper::class)
class QadminApplication

fun main(args: Array<String>) {
    runApplication<QadminApplication>(*args)
}

@Component
class StartupBanner(
    private val appProps: AppProps,
    private val env: Environment,
) : ApplicationRunner {

    override fun run(args: ApplicationArguments) {
        val appEnv = appProps.env
        val port = env.getProperty("server.port", "9311")
        val prefix = appProps.apiPrefix
        val localIp = getLocalIp()
        val bizTime = LocalDateTime.now(TimeUtil.BIZ_ZONE).format(DateTimeFormatter.ofPattern("yyyy-MM-dd HH:mm:ss"))
        val pid = ProcessHandle.current().pid()

        println()
        println("     ${ESC}[36m[PID $pid] App running at:${ESC}[0m")
        println("     - APP_ENV:  ${ESC}[32m$appEnv${ESC}[0m")
        println("     - Locale:   ${ESC}[32m${LocalDateTime.now()}${ESC}[0m")
        println("     - 业务时区: ${ESC}[33m$bizTime${ESC}[0m")
        println("     - Local:    ${ESC}[32mhttp://localhost:$port$prefix/${ESC}[0m")
        println("     - Network:  ${ESC}[32mhttp://$localIp:$port$prefix/${ESC}[0m")
        println()
    }

    private fun getLocalIp(): String {
        try {
            for (ni in NetworkInterface.getNetworkInterfaces()) {
                if (!ni.isUp || ni.isLoopback) continue
                for (addr in ni.inetAddresses) {
                    if (addr.isLoopbackAddress || addr.isLinkLocalAddress) continue
                    if (addr is Inet4Address) return addr.hostAddress
                }
            }
        } catch (_: Exception) {}
        return "127.0.0.1"
    }
}
