import { ChangeDetectionStrategy, Component, OnInit } from '@angular/core';
import { Observable, shareReplay } from 'rxjs';
import { SystemApiService } from '../services/system.service';
import { LayoutService } from './service/app.layout.service';
import { SystemInfo as ISystemInfo } from 'src/app/generated';

@Component({
  changeDetection: ChangeDetectionStrategy.Eager,
  standalone: false,
  selector: 'app-menu',
  templateUrl: './app.menu.component.html'
})
export class AppMenuComponent implements OnInit {
  public info$!: Observable<ISystemInfo>;

  model: any[] = [];

  constructor(public layoutService: LayoutService,
    private systemService: SystemApiService,
  ) {
    this.info$ = this.systemService.getInfo().pipe(shareReplay({ refCount: true, bufferSize: 1 }))
  }

  ngOnInit() {
    this.model = [
      {
        label: 'Mining',
        items: [
          { label: 'Dashboard', icon: 'pi pi-fw pi-chart-line', routerLink: ['/'] },
          { label: 'Swarm', icon: 'pi pi-fw pi-sitemap', routerLink: ['swarm'] },
          { label: 'Logs', icon: 'pi pi-fw pi-list', routerLink: ['logs'] },
          { label: 'System', icon: 'pi pi-fw pi-wave-pulse', routerLink: ['system'] },
          { label: 'Pool', icon: 'pi pi-fw pi-server', routerLink: ['pool'] },
        ]
      }, { label: 'Device', items: [
          { label: 'Network', icon: 'pi pi-fw pi-wifi', routerLink: ['network'] },
          { label: 'Settings', icon: 'pi pi-fw pi-cog', routerLink: ['settings'] },
          { label: 'Theme', icon: 'pi pi-fw pi-palette', routerLink: ['design'] },
          { label: 'Update', icon: 'pi pi-fw pi-sync', routerLink: ['update'] },
        ]
      }, { label: 'Resources', items: [

          { label: 'Whitepaper', icon: 'pi pi-fw pi-bitcoin', url: '/bitcoin.pdf', target: '_blank' },
        ]
      }
    ];
  }
}
