def root = new File(args[0])
def components = ['server_go', 'server', 'server_rust', 'server_admin_ui']
int cases = 0
components.each { component ->
    [false, true].each { verifyOnly ->
        def file = new File(root, component + '/' + (verifyOnly ? 'Jenkinsfile_ci' : 'Jenkinsfile'))
        ['manual', 'push', 'upstream'].each { cause ->
            def binding = new Binding()
            def env = [JOB_NAME: 'qadmin_' + component, GIT_COMMIT: 'a' * 40]
            int deployments = 0
            boolean allowed = true
            def commands = []
            binding.setVariable('env', env)
            binding.setVariable('any', 'any')
            binding.setVariable('currentBuild', [getBuildCauses: { String type ->
                assert type == 'hudson.model.Cause$UserIdCause'
                cause == 'manual' ? [[_class: type]] : []
            }])
            ['pipeline', 'stages', 'script'].each { name -> binding.setVariable(name, { Closure body -> body() }) }
            ['options', 'tools', 'environment', 'post'].each { name -> binding.setVariable(name, { Closure body -> }) }
            binding.setVariable('agent', { value -> })
            binding.setVariable('stage', { String name, Closure body -> allowed = true; body() })
            binding.setVariable('when', { Closure body -> body() })
            binding.setVariable('expression', { Closure body -> allowed = body() })
            binding.setVariable('steps', { Closure body -> if (allowed) body() })
            binding.setVariable('sh', { value ->
                if (value instanceof Map) return value.script.contains('ci_artifact.mjs describe') ? env.GIT_COMMIT + '\n7\nci_7_aaaaaaaaaaaa\n' : env.GIT_COMMIT
                commands << value
                if (value.contains('deploy_ci_ssh.sh')) deployments++
            })
            binding.setVariable('retry', { int count, Closure body -> body() })
            binding.setVariable('timeout', { Map value, Closure body -> body() })
            binding.setVariable('usernamePassword', { Map value -> value })
            binding.setVariable('withCredentials', { List creds, Closure body -> body() })
            binding.setVariable('withEnv', { List vars, Closure body -> body() })
            new GroovyShell(binding).evaluate(file)
            assert commands.any { it.contains('ci_artifact.mjs ensure ') }
            assert deployments == (!verifyOnly && cause == 'manual' ? 1 : 0)
            assert commands.any { it.contains('prepare-current') } == (deployments == 1)
            assert file.text.contains('buildDiscarder')
            assert !(file.text =~ /copyArtifacts|copyArtifactPermission|readJSON|JsonSlurper|lastSuccessful|pollSCM|parameters\s*\{|sshPublisher/)
            cases++
        }
    }
}
println "qadmin actual pipeline source cause checks: ${cases} passed; no real Jenkins/deployment used"
