# Windows development environment for Tinky Winkey.
Vagrant.configure("2") do |config|
  config.vm.box = "gusztavvargadr/windows-11"
  config.vm.box_version = "2607.1.0"
  # Resume interrupted transfers and retry truncated responses/network errors.
  config.vm.box_download_options = {
    "retry" => "12", "retry-all-errors" => true, "retry-delay" => "10"
  }
  config.vm.guest = :windows
  config.vm.communicator = "winrm"
  config.vm.hostname = "tinky-dev"
  config.vm.boot_timeout = 1200
  config.winrm.timeout = 1800

  config.vm.synced_folder ".", "/vagrant", disabled: true
  config.vm.synced_folder ".", "C:/workspace/tinky-winkey", type: "virtualbox"

  config.vm.provider "virtualbox" do |vb|
    vb.name = "tinky-winkey-dev"
    vb.gui = true
    vb.memory = Integer(ENV.fetch("TINKY_VM_MEMORY", "8192"))
    vb.cpus = Integer(ENV.fetch("TINKY_VM_CPUS", "4"))
    vb.customize ["modifyvm", :id, "--clipboard-mode", "disabled"]
    vb.customize ["modifyvm", :id, "--drag-and-drop", "disabled"]
  end

  config.vm.provision "shell", path: "provision/windows.ps1", privileged: true
end
