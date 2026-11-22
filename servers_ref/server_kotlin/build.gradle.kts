import org.jetbrains.kotlin.gradle.dsl.JvmTarget
import org.jetbrains.kotlin.gradle.tasks.KotlinCompile

plugins {
    kotlin("jvm") version "2.0.21"
    kotlin("plugin.spring") version "2.0.21"
    id("org.springframework.boot") version "3.3.5"
    id("io.spring.dependency-management") version "1.1.6"
}

group = "com.qadmin"
version = "0.1.0"

java {
    sourceCompatibility = JavaVersion.VERSION_21
}

repositories {
    // 国内优先，失败回退中央仓库
    maven("https://maven.aliyun.com/repository/public")
    mavenCentral()
}

dependencies {
    // Spring Boot
    implementation("org.springframework.boot:spring-boot-starter-web")
    implementation("org.springframework.boot:spring-boot-starter-security")
    implementation("org.springframework.boot:spring-boot-starter-data-redis")
    implementation("org.springframework.boot:spring-boot-starter-validation")
    implementation("org.springframework.boot:spring-boot-starter-aop")

    // Kotlin
    implementation("org.jetbrains.kotlin:kotlin-reflect")
    implementation("com.fasterxml.jackson.module:jackson-module-kotlin")

    // MyBatis-Plus（Spring Boot 3 专用 starter）
    implementation("com.baomidou:mybatis-plus-spring-boot3-starter:3.5.9")
    // v3.5.9 起 SQL 解析类拦截器（分页/多租户）拆分到独立模块，需单独引入
    implementation("com.baomidou:mybatis-plus-jsqlparser:3.5.9")
    runtimeOnly("com.mysql:mysql-connector-j")

    // JWT
    implementation("com.auth0:java-jwt:4.4.0")

    // Swagger / OpenAPI
    implementation("org.springdoc:springdoc-openapi-starter-webmvc-ui:2.6.0")

    // Excel 导入导出
    implementation("org.apache.poi:poi-ooxml:5.3.0")

    // 邮件发送（mail 模块；按账号动态构造 JavaMailSenderImpl）
    implementation("org.springframework.boot:spring-boot-starter-mail")

    // WebSocket（infra/websocket）
    implementation("org.springframework.boot:spring-boot-starter-websocket")

    testImplementation("org.springframework.boot:spring-boot-starter-test")
}

kotlin {
    compilerOptions {
        freeCompilerArgs.addAll("-Xjsr305=strict", "-java-parameters")
        jvmTarget.set(JvmTarget.JVM_21)
    }
}

tasks.withType<KotlinCompile> {
    compilerOptions {
        jvmTarget.set(JvmTarget.JVM_21)
    }
}

tasks.withType<JavaCompile> {
    options.compilerArgs.add("-parameters")
    options.encoding = "UTF-8"
}

tasks.withType<Test> {
    useJUnitPlatform()
}

// Local isolated frontend-observability fixture. Does not start the full application.
tasks.register<JavaExec>("frontendFixture") {
    dependsOn(tasks.named("testClasses"))
    classpath = sourceSets["test"].runtimeClasspath
    mainClass.set("com.qadmin.modules.monitor.frontend.FrontendLiveFixture")
}
tasks.register("writeFrontendFixtureClasspath") {
    dependsOn(tasks.named("testClasses"))
    doLast { layout.buildDirectory.file("frontend_fixture_classpath.txt").get().asFile.writeText(sourceSets["test"].runtimeClasspath.asPath) }
}

tasks.named<org.springframework.boot.gradle.tasks.bundling.BootJar>("bootJar") {
    archiveFileName.set("qadmin_kotlin.jar")
}
